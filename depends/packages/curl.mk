package=curl
$(package)_version=7.79.1
$(package)_download_path=https://curl.se/download
$(package)_file_name=curl-$($(package)_version).tar.xz
$(package)_sha256_hash=0606f74b1182ab732a17c11613cbbaf7084f2e6cca432642d0e3ad7c224c3689
$(package)_dependencies=openssl zlib

define $(package)_set_vars
$(package)_config_opts=--disable-shared --enable-static
$(package)_config_opts+=--with-ssl=$(host_prefix)
$(package)_config_opts+=--with-zlib=$(host_prefix)
$(package)_config_opts+=--without-libidn2 --without-nghttp2 --without-brotli --without-zstd
$(package)_config_opts+=--without-libpsl --without-libssh2 --without-librtmp
$(package)_config_opts+=--disable-ldap --disable-ldaps --disable-rtsp --disable-dict
$(package)_config_opts+=--disable-telnet --disable-tftp --disable-pop3 --disable-imap
$(package)_config_opts+=--disable-smb --disable-smtp --disable-gopher --disable-manual
$(package)_config_opts+=--enable-ipv6 --enable-threaded-resolver
$(package)_config_opts+=--with-ca-fallback
# Windows: OpenSSL needs crypt32/ws2_32/gdi32; curl also needs them
$(package)_config_opts_mingw32+=LIBS="-lcrypt32 -lws2_32 -lgdi32 -ladvapi32"
endef

define $(package)_config_cmds
  $($(package)_autoconf)
endef

define $(package)_build_cmds
  $(MAKE)
endef

define $(package)_stage_cmds
  $(MAKE) DESTDIR=$($(package)_staging_dir) install
endef

define $(package)_postprocess_cmds
  rm -f lib/*.la
endef
