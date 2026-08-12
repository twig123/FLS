package=zlib
$(package)_version=1.2.13
$(package)_download_path=https://zlib.net/fossils
$(package)_file_name=zlib-$($(package)_version).tar.gz
$(package)_sha256_hash=b3a24de97a8fdbc835b9833169501030b8977031bcb54b3b3ac13740f846ab30

define $(package)_set_vars
$(package)_config_opts=--static
$(package)_config_opts_linux=--prefix=$(host_prefix)
$(package)_config_opts_mingw32=--prefix=$(host_prefix)
endef

define $(package)_config_cmds
  ./configure $($(package)_config_opts) --zprefix=0
endef

define $(package)_build_cmds
  $(MAKE)
endef

define $(package)_stage_cmds
  $(MAKE) DESTDIR=$($(package)_staging_dir) install
endef

define $(package)_postprocess_cmds
  rm -f lib/*.la && \
  sed -i 's|^Libs:.*|Libs: -L$${libdir} -Wl,--whole-archive -lz -Wl,--no-whole-archive|' lib/pkgconfig/zlib.pc
endef