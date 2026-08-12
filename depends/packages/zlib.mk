package=zlib
$(package)_version=1.2.13
$(package)_download_path=https://zlib.net/fossils
$(package)_file_name=zlib-$($(package)_version).tar.gz
$(package)_sha256_hash=b3a24de97a8fdbc835b9833169501030b8977031bcb54b3b3ac13740f846ab30

define $(package)_set_vars
$(package)_config_opts=--static
$(package)_config_opts_linux=--prefix=$(host_prefix)
$(package)_config_opts_mingw32=--prefix=$(host_prefix) --static
# zlib ./configure does not honor --host; force cross tools for mingw
$(package)_config_env_mingw32=CHOST=$(host) CC=$(host)-gcc AR=$(host)-ar RANLIB=$(host)-ranlib
$(package)_build_env_mingw32=CHOST=$(host) CC=$(host)-gcc AR=$(host)-ar RANLIB=$(host)-ranlib
$(package)_config_env+=CC="$$($(package)_cc)"
endef

define $(package)_config_cmds
  ./configure $($(package)_config_opts)
endef

define $(package)_build_cmds
  $(MAKE) libz.a
endef

define $(package)_stage_cmds
  $(MAKE) DESTDIR=$($(package)_staging_dir) install
endef

define $(package)_postprocess_cmds
  rm -f lib/*.la && \
  if test -f lib/pkgconfig/zlib.pc; then \
    sed -i 's|^Libs:.*|Libs: -L$${libdir} -lz|' lib/pkgconfig/zlib.pc; \
  fi
endef
