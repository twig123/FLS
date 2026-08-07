package=curl
$(package)_version=7.79.1
$(package)_download_path=https://curl.se/download
$(package)_file_name=curl-$($(package)_version).tar.xz
$(package)_sha256_hash=0606f74b1182ab732a17c11613cbbaf7084f2e6cca432642d0e3ad7c224c3689

define $(package)_set_vars
$(package)_config_opts=--disable-shared --enable-static --without-ssl --without-zlib --without-libidn2 --without-nghttp2 --without-brotli --without-zstd --disable-threaded-resolver --disable-ipv6 --disable-unix-sockets --disable-ntlm-wb --disable-ldap --disable-ldaps --disable-rtsp --disable-dict --disable-telnet --disable-tftp --disable-pop3 --disable-imap --disable-smb --disable-smtp --disable-gopher --disable-file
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