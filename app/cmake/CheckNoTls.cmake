# Fails the build when an executable has thread-local storage (a TLS segment).
#
# On a Sailfish phone the graphics driver is an Android library, loaded through
# libhybris, and Android libraries use fixed slots right behind the thread
# pointer. That is exactly where the thread-locals of an executable go, so the
# two overwrite each other: a protobuf debug hook, null by design, held a
# pointer there and was called (https://github.com/IvanVojtko/carfish/issues/4).
#
# Usage: cmake -DREADELF=<readelf> -DBINARY=<file> -P CheckNoTls.cmake
execute_process(
    COMMAND ${CMAKE_COMMAND} -E env LC_ALL=C ${READELF} -lW ${BINARY}
    OUTPUT_VARIABLE segments
    ERROR_VARIABLE errors
    RESULT_VARIABLE result)
if(NOT result EQUAL 0 OR NOT segments MATCHES "LOAD")
    message(FATAL_ERROR "CheckNoTls: cannot read the segments of ${BINARY}: ${errors}")
endif()
if(segments MATCHES "\n +TLS +0x")
    message(FATAL_ERROR
        "${BINARY} has thread-local storage, which crashes on phones whose "
        "graphics driver uses the same memory. Look for thread_local or __thread "
        "(readelf -sW ${BINARY} | grep TLS), or for a build without NDEBUG: "
        "protobuf then adds thread-locals of its own.")
endif()
