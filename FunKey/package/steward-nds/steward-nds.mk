# JackyYuenDacai/nds t113-s4. The binary core needs glibc, unlike the
# system toolchain. Keep its entire runtime private to this application.
STEWARD_NDS_VERSION = 1f1569869d750dd66a8241f7718a5dcf42d64aee
STEWARD_NDS_SITE_METHOD = git
STEWARD_NDS_SITE = https://github.com/JackyYuenDacai/nds.git
STEWARD_NDS_LICENSE = LGPL-2.1, Proprietary (DraStic)
STEWARD_NDS_LICENSE_FILES = LICENSE drastic/readme.txt
STEWARD_NDS_REDISTRIBUTE = NO
STEWARD_NDS_CROSS ?= arm-linux-gnueabihf-
STEWARD_NDS_POOL = https://ports.ubuntu.com/ubuntu-ports/pool/main
STEWARD_NDS_EXTRA_DOWNLOADS = \
	$(STEWARD_NDS_POOL)/a/alsa-lib/libasound2_1.2.6.1-1ubuntu1_armhf.deb \
	$(STEWARD_NDS_POOL)/b/brotli/libbrotli1_1.0.9-2build6_armhf.deb \
	$(STEWARD_NDS_POOL)/f/freetype/libfreetype6_2.11.1+dfsg-1build1_armhf.deb \
	$(STEWARD_NDS_POOL)/j/json-c/libjson-c-dev_0.15-2build4_armhf.deb

define STEWARD_NDS_BUILD_CMDS
	$(INSTALL) -m 0644 "$(STEWARD_NDS_PKGDIR)/t113_nds_menu.h" "$(@D)/t113/"
	$(HOSTCC) -std=gnu11 -O2 -Wall -Wextra -Werror -I"$(@D)/t113" \
		"$(STEWARD_NDS_PKGDIR)/test_nds_menu.c" -o "$(@D)/test-nds-menu"
	"$(@D)/test-nds-menu"
	set -e; for f in $(notdir $(STEWARD_NDS_EXTRA_DOWNLOADS)); do \
		dpkg-deb -x "$(STEWARD_NDS_DL_DIR)/$$f" "$(@D)/armhf"; \
	done
	cd $(@D) && CROSS="$(STEWARD_NDS_CROSS)" JSON_INCLUDE="$(@D)/armhf/usr/include" \
		$(MAKE) -f Makefile.t113 test all
endef

define STEWARD_NDS_INSTALL_TARGET_CMDS
	cd $(@D) && CROSS="$(STEWARD_NDS_CROSS)" \
		$(SHELL) $(STEWARD_NDS_PKGDIR)/install.sh $(TARGET_DIR)/usr/games
	$(INSTALL) -m 0755 $(STEWARD_NDS_PKGDIR)/launch.sh $(TARGET_DIR)/usr/games/drastic/launch.sh
	if [ ! -e $(TARGET_DIR)/lib/ld-linux-armhf.so.3 ] && [ ! -L $(TARGET_DIR)/lib/ld-linux-armhf.so.3 ]; then \
		ln -s ../usr/games/drastic/hack/lib/ld-linux-armhf.so.3 $(TARGET_DIR)/lib/ld-linux-armhf.so.3; \
	fi
endef

$(eval $(generic-package))
