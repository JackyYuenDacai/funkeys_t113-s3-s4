# Native armhf ports with a private SDL, separate from the system musl SDL.
MIYOO64_VERSION = 1.6.1
MIYOO64_SITE = https://www.libsdl.org/release
MIYOO64_SOURCE = SDL-1.2.15.tar.gz
MIYOO64_EXTRA_DOWNLOADS = https://github.com/mr-finster/miyoo64/releases/download/$(MIYOO64_VERSION)/Miyoo64-all-miyoo.zip
MIYOO64_LICENSE = LGPL-2.1+ (SDL), MIT (Miyoo64), various (ports)
MIYOO64_LICENSE_FILES = COPYING
MIYOO64_REDISTRIBUTE = NO
MIYOO64_DEPENDENCIES = steward-nds openssl alsa-lib

define MIYOO64_BUILD_CMDS
	cd "$(@D)" && CROSS="$(STEWARD_NDS_CROSS)" $(SHELL) "$(MIYOO64_PKGDIR)/build.sh" \
		"$(STAGING_DIR)" "$(TARGET_DIR)/usr/games/drastic/hack/lib"
	$(TARGET_CC) $(TARGET_CFLAGS) $(TARGET_LDFLAGS) \
		-o "$(@D)/miyoo64" "$(MIYOO64_PKGDIR)/launcher.c" -lcrypto
	python3 "$(MIYOO64_PKGDIR)/stage.py" "$(MIYOO64_DL_DIR)/Miyoo64-all-miyoo.zip" "$(@D)/out/usr"
endef

define MIYOO64_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 "$(@D)/miyoo64" "$(TARGET_DIR)/usr/games/miyoo64"
	cp -a "$(@D)/out/usr/." "$(TARGET_DIR)/usr/"
	cp -a "$(@D)/out/lib/." "$(TARGET_DIR)/usr/lib/miyoo64/"
	$(INSTALL) -m 0644 "$(MIYOO64_PKGDIR)/Miyoo64-LICENSE" "$(TARGET_DIR)/usr/share/miyoo64/"
	$(INSTALL) -m 0644 "$(@D)/COPYING" "$(TARGET_DIR)/usr/share/miyoo64/SDL-COPYING"
endef

$(eval $(generic-package))
