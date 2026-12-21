# gecko-camera headers

The two public headers of [gecko-camera](https://github.com/sailfishos/gecko-camera)
0.1.10 (LGPL-2.1-or-later, see `LICENSE`), unchanged: the interface of the
library Sailfish OS's browser uses for cameras and hardware video codecs.

Carfish only compiles against them. The library itself (`libgeckocamera.so.0`)
is loaded at run time, when the hardware video encoder is switched on, so the
package needs neither it nor a hardware codec to install and run
(`app/src/media/hwencoder.cpp`).
