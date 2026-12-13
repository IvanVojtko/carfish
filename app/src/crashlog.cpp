#include "crashlog.h"

#include <csignal>
#include <cstdint>
#include <cstring>
#include <fcntl.h>
#include <initializer_list>
#include <sys/syscall.h>
#include <ucontext.h>
#include <unistd.h>
#if defined(__GLIBC__)
#include <execinfo.h>
#endif

// Everything the handler calls must be async-signal-safe: no malloc, no stdio,
// no Qt. It formats into fixed buffers and uses open/read/write only.

namespace {

char g_path[512];
char g_version[160];
int g_fd = -1;                // opened at install; used if the log can't be opened at crash time
int g_probe[2] = { -1, -1 };  // pipe for reading memory that may not be mapped
const char *volatile g_stage = nullptr;

struct Line {
    char buf[256];
    size_t n = 0;
    void add(const char *s) { while (*s && n < sizeof(buf) - 1) buf[n++] = *s++; }
    void hex(uintptr_t v)
    {
        char tmp[2 * sizeof(v)];
        int i = 0;
        do { tmp[i++] = "0123456789abcdef"[v & 0xf]; v >>= 4; } while (v && i < int(sizeof(tmp)));
        add("0x");
        while (i > 0 && n < sizeof(buf) - 1) buf[n++] = tmp[--i];
    }
    void dec(long v)
    {
        char tmp[24];
        int i = 0;
        if (v < 0) { add("-"); v = -v; }
        do { tmp[i++] = char('0' + v % 10); v /= 10; } while (v && i < int(sizeof(tmp)));
        while (i > 0 && n < sizeof(buf) - 1) buf[n++] = tmp[--i];
    }
    void flush(int fd) { buf[n++] = '\n'; (void)!::write(fd, buf, n); n = 0; }
};

struct Regs { uintptr_t pc = 0, lr = 0, sp = 0, fp = 0; };

Regs readRegs(void *ucontext)
{
    Regs r;
    const ucontext_t *uc = static_cast<const ucontext_t *>(ucontext);
    if (!uc)
        return r;
#if defined(__aarch64__)
    r.pc = uintptr_t(uc->uc_mcontext.pc);
    r.sp = uintptr_t(uc->uc_mcontext.sp);
    r.fp = uintptr_t(uc->uc_mcontext.regs[29]);
    r.lr = uintptr_t(uc->uc_mcontext.regs[30]);
#elif defined(__arm__)
    r.pc = uintptr_t(uc->uc_mcontext.arm_pc);
    r.sp = uintptr_t(uc->uc_mcontext.arm_sp);
    r.fp = uintptr_t(uc->uc_mcontext.arm_fp);
    r.lr = uintptr_t(uc->uc_mcontext.arm_lr);
#elif defined(__x86_64__)
    r.pc = uintptr_t(uc->uc_mcontext.gregs[REG_RIP]);
    r.sp = uintptr_t(uc->uc_mcontext.gregs[REG_RSP]);
    r.fp = uintptr_t(uc->uc_mcontext.gregs[REG_RBP]);
#elif defined(__i386__)
    r.pc = uintptr_t(uc->uc_mcontext.gregs[REG_EIP]);
    r.sp = uintptr_t(uc->uc_mcontext.gregs[REG_ESP]);
    r.fp = uintptr_t(uc->uc_mcontext.gregs[REG_EBP]);
#endif
    return r;
}

// Copies memory that may not be mapped, without faulting: the kernel does the
// read (into a pipe) and answers EFAULT instead.
bool readMemory(uintptr_t addr, void *out, size_t size)
{
    if (g_probe[0] < 0 || !addr)
        return false;
    const ssize_t put = ::write(g_probe[1], reinterpret_cast<const void *>(addr), size);
    if (put <= 0)
        return false;
    return ::read(g_probe[0], out, size_t(put)) == put && size_t(put) == size;
}

// The executable mappings of the process, read from /proc/self/maps at crash
// time. `base` is where the file's first mapping starts, so address - base is
// the offset addr2line and objdump use.
struct Mapping {
    uintptr_t start, end, base;
    char name[96];
};
constexpr int kMaxMappings = 384;
Mapping g_maps[kMaxMappings];
int g_mapCount = 0;

void addMapping(const char *line, size_t len, char *curFile, uintptr_t &curBase)
{
    size_t p = 0;
    auto hex = [&](uintptr_t &v) {
        v = 0;
        for (; p < len; ++p) {
            const char c = line[p];
            const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
            if (d < 0)
                break;
            v = (v << 4) | uintptr_t(d);
        }
    };
    // "start-end perms offset dev inode   path"
    uintptr_t start, end, offset;
    hex(start);
    if (p >= len || line[p] != '-')
        return;
    ++p;
    hex(end);
    if (p + 5 >= len || line[p] != ' ')
        return;
    const bool exec = line[p + 3] == 'x';
    p += 6;
    hex(offset);
    for (int field = 0; field < 2; ++field) { // dev, inode
        while (p < len && line[p] == ' ') ++p;
        while (p < len && line[p] != ' ') ++p;
    }
    while (p < len && line[p] == ' ') ++p;

    // Keep the end of a long path: the file name is what matters.
    const bool isFile = p < len && line[p] == '/';
    char name[sizeof(Mapping::name)];
    size_t nameLen = len - p;
    if (nameLen > sizeof(name) - 1) {
        p += nameLen - (sizeof(name) - 1);
        nameLen = sizeof(name) - 1;
    }
    std::memcpy(name, line + p, nameLen);
    name[nameLen] = '\0';

    uintptr_t base = start;
    if (isFile) {
        if (std::strcmp(name, curFile) != 0) {
            std::memcpy(curFile, name, nameLen + 1);
            curBase = start - offset;
        }
        base = curBase;
    }
    if (!exec || g_mapCount >= kMaxMappings)
        return;
    Mapping &m = g_maps[g_mapCount++];
    m.start = start;
    m.end = end;
    m.base = base;
    std::memcpy(m.name, name, nameLen + 1);
}

void loadMappings()
{
    g_mapCount = 0;
    const int maps = ::open("/proc/self/maps", O_RDONLY | O_CLOEXEC);
    if (maps < 0)
        return;
    char curFile[sizeof(Mapping::name)] = "";
    uintptr_t curBase = 0;
    char buf[4096];
    char line[512];
    size_t len = 0;
    ssize_t got;
    while ((got = ::read(maps, buf, sizeof(buf))) > 0) {
        for (ssize_t i = 0; i < got; ++i) {
            if (buf[i] != '\n') {
                if (len < sizeof(line))
                    line[len++] = buf[i];
                continue;
            }
            addMapping(line, len, curFile, curBase);
            len = 0;
        }
    }
    ::close(maps);
}

const Mapping *findMapping(uintptr_t addr)
{
    for (int i = 0; i < g_mapCount; ++i) {
        if (addr >= g_maps[i].start && addr < g_maps[i].end)
            return &g_maps[i];
    }
    return nullptr;
}

// "  label 0xaddress  /usr/lib64/libfoo.so+0xoffset"
void writeAddress(int fd, const char *label, long number, uintptr_t addr)
{
    Line l;
    l.add("  ");
    l.add(label);
    if (number >= 0)
        l.dec(number);
    l.add(" ");
    l.hex(addr);
    if (const Mapping *m = findMapping(addr)) {
        l.add("  ");
        l.add(m->name[0] ? m->name : "[unnamed code]");
        l.add("+");
        l.hex(addr - m->base);
    } else {
        l.add("  (not code)");
    }
    l.flush(fd);
}

void writeRegisters(int fd, void *ucontext)
{
#if defined(__aarch64__)
    const ucontext_t *uc = static_cast<const ucontext_t *>(ucontext);
    if (!uc)
        return;
    Line l;
    for (int i = 0; i < 31; ++i) {
        l.add("  x");
        l.dec(i);
        l.add(" ");
        l.hex(uintptr_t(uc->uc_mcontext.regs[i]));
        if (i % 4 == 3 || i == 30)
            l.flush(fd);
    }
#else
    (void)fd;
    (void)ucontext;
#endif
}

// Follows the frame records ({caller's frame, return address}) that compilers
// keep on arm64 and, when built with frame pointers, on x86. Unlike
// backtrace() it does not need to make sense of the place that crashed, which
// is what fails after a jump to a bad address.
int writeCallers(int fd, uintptr_t fp)
{
    int count = 0;
#if defined(__aarch64__) || defined(__x86_64__) || defined(__i386__)
    while (count < 40) {
        uintptr_t record[2];
        if ((fp & (sizeof(uintptr_t) - 1)) || !readMemory(fp, record, sizeof(record)))
            break;
        if (!findMapping(record[1]))
            break;
        writeAddress(fd, "#", ++count, record[1]);
        if (record[0] <= fp)
            break;
        fp = record[0];
    }
#else
    (void)fd;
    (void)fp;
#endif
    return count;
}

// The fallback when there is no usable chain of frames: every word near the
// top of the stack that points into code. Some are stale, but the real return
// addresses are among them, nearest first.
void writeStackWords(int fd, uintptr_t sp)
{
    int found = 0;
    for (int i = 0; i < 512 && found < 32; ++i) {
        uintptr_t word;
        if (!readMemory(sp + uintptr_t(i) * sizeof(word), &word, sizeof(word)))
            break;
        if (findMapping(word)) {
            writeAddress(fd, "sp+", long(i * sizeof(word)), word);
            ++found;
        }
    }
}

void report(int fd, int sig, siginfo_t *info, void *ucontext)
{
    const char *name = sig == SIGSEGV ? "SIGSEGV" : sig == SIGABRT ? "SIGABRT" : sig == SIGBUS ? "SIGBUS"
                     : sig == SIGFPE ? "SIGFPE" : sig == SIGILL ? "SIGILL" : "signal";
    Line l;
    l.add("CRASH: Carfish ");
    l.add(g_version);
    l.add(" died on ");
    l.add(name);
    l.flush(fd);
    // The plain facts first: each later step reads more of a process that is
    // already broken, and if one of them faults nothing more gets written.
    const Regs regs = readRegs(ucontext);
    const long tid = long(::syscall(SYS_gettid));
    l.add("  pc ");
    l.hex(regs.pc);
    if (info && info->si_code > 0 && (sig == SIGSEGV || sig == SIGBUS)) { // a real fault, not kill()
        l.add(" fault address ");
        l.hex(uintptr_t(info->si_addr));
    }
    l.add(tid == long(::getpid()) ? " in the main thread" : " in thread ");
    if (tid != long(::getpid()))
        l.dec(tid);
    l.flush(fd);
    if (const char *stage = g_stage) {
        l.add("  while ");
        l.add(stage);
        l.flush(fd);
    }

    loadMappings();
    writeAddress(fd, "pc", -1, regs.pc);
    if (regs.lr) {
        // On ARM the caller's address survives a call through a bad pointer.
        writeAddress(fd, "lr (return address)", -1, regs.lr);
    } else if (!findMapping(regs.pc)) {
        // On x86 the call pushed it.
        uintptr_t ret = 0;
        if (readMemory(regs.sp, &ret, sizeof(ret)))
            writeAddress(fd, "return address at sp", -1, ret);
    }
    l.add("  sp ");
    l.hex(regs.sp);
    l.add(" fp ");
    l.hex(regs.fp);
    l.flush(fd);
    writeRegisters(fd, ucontext);

    l.add("  callers, nearest first:");
    l.flush(fd);
    if (writeCallers(fd, regs.fp) < 3) {
        l.add("  stack words that point into code:");
        l.flush(fd);
        writeStackWords(fd, regs.sp);
    }
#if defined(__GLIBC__)
    l.add("  backtrace:");
    l.flush(fd);
    void *frames[48];
    const int depth = backtrace(frames, 48);
    backtrace_symbols_fd(frames, depth, fd);
#endif
}

void handler(int sig, siginfo_t *info, void *ucontext)
{
    int fd = ::open(g_path, O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC, 0644);
    if (fd < 0)
        fd = g_fd;
    if (fd >= 0)
        report(fd, sig, info, ucontext);
    ::signal(sig, SIG_DFL);
    ::raise(sig);
}

void copy(char *to, size_t size, const char *from)
{
    size_t n = 0;
    for (; from && from[n] && n < size - 1; ++n)
        to[n] = from[n];
    to[n] = '\0';
}

} // namespace

namespace crashlog {

void install(const char *logPath, const char *version)
{
    copy(g_path, sizeof(g_path), logPath);
    copy(g_version, sizeof(g_version), version);
    g_fd = ::open(g_path, O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC, 0644);
    if (::pipe2(g_probe, O_NONBLOCK | O_CLOEXEC) != 0)
        g_probe[0] = g_probe[1] = -1;
#if defined(__GLIBC__)
    // backtrace() loads libgcc on first use, which is not safe inside a signal
    // handler; warm it up now.
    void *warm[1];
    backtrace(warm, 1);
#endif
    struct sigaction sa;
    std::memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = handler;
    sa.sa_flags = SA_SIGINFO | SA_RESETHAND; // a second fault kills us the normal way
    sigemptyset(&sa.sa_mask);
    for (int sig : { SIGSEGV, SIGABRT, SIGBUS, SIGFPE, SIGILL })
        ::sigaction(sig, &sa, nullptr);
}

void setStage(const char *stage)
{
    g_stage = stage;
}

} // namespace crashlog
