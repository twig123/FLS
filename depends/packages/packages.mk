packages:=boost openssl libevent gmp curl protobuf zlib

qt_native_packages = native_protobuf
# qt is only in OS-specific lists (combined with qt_packages in Makefile)
qt_packages = qrencode
qt_linux_packages:=qt expat libxcb xcb_proto libXau xproto freetype fontconfig libxkbcommon libxcb_util libxcb_util_render libxcb_util_keysyms libxcb_util_image libxcb_util_wm
qt_darwin_packages=qt
qt_mingw32_packages=qt

wallet_packages=bdb

zmq_packages=zeromq

upnp_packages=

$(host_arch)_$(host_os)_native_packages += native_b2
