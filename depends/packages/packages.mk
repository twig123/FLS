packages:= openssl gmp curl protobuf zlib

boost_packages = boost

libevent_packages = libevent

qrencode_linux_packages = qrencode
qrencode_darwin_packages = qrencode
qrencode_mingw32_packages = qrencode

zlib_packages = zlib
zlib_linux_packages = zlib
zlib_darwin_packages = zlib
zlib_mingw32_packages = zlib

qt_linux_packages:=qt expat libxcb xcb_proto libXau xproto freetype fontconfig libxkbcommon libxcb_util libxcb_util_render libxcb_util_keysyms libxcb_util_image libxcb_util_wm
qt_darwin_packages=qt
qt_mingw32_packages=
qt_packages=qt

qt_native_packages = native_protobuf

protobuf_packages = protobuf

bdb_packages=bdb
sqlite_packages=sqlite

zmq_packages=zeromq

multiprocess_packages = libmultiprocess capnp
multiprocess_native_packages = native_libmultiprocess native_capnp

usdt_linux_packages=systemtap

$(host_arch)_$(host_os)_native_packages += native_b2