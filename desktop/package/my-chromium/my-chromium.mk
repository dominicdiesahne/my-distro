################################################################################
#
# my-chromium: the Chromium web browser, Debian 13's build (signed packages
# with security updates; Buildroot has no Chromium, and compiling it needs
# more memory than a build machine usually has). my-distro's glibc is the
# same version as Debian 13's. The libraries Chromium needs that the image
# doesn't have come from Debian too and go into /usr/lib/chromium/deps,
# which only Chromium uses (RUNPATH), so they can't clash with the image's.
# The list is debs.mk, written by update-debs.py, which also writes the
# checksums (my-chromium.hash).
#
################################################################################

include $(BR2_EXTERNAL_MY_DISTRO_PATH)/package/my-chromium/debs.mk

MY_CHROMIUM_VERSION = 156.0.8078.114
MY_CHROMIUM_SOURCE = $(notdir $(firstword $(MY_CHROMIUM_DEB_URLS)))
MY_CHROMIUM_SITE = $(patsubst %/,%,$(dir $(firstword $(MY_CHROMIUM_DEB_URLS))))
MY_CHROMIUM_EXTRA_DOWNLOADS = $(wordlist 2,999,$(MY_CHROMIUM_DEB_URLS))
MY_CHROMIUM_LICENSE = BSD-3-Clause and others (Chromium), see the Debian copyright files
MY_CHROMIUM_LICENSE_FILES = usr/share/doc/chromium/copyright
MY_CHROMIUM_DEPENDENCIES = host-patchelf

# The languages my-distro has (po/), besides en-US
MY_CHROMIUM_LOCALES = en-US de es fr it pl ro tr

# A .deb is an ar archive with data.tar.xz inside
define MY_CHROMIUM_EXTRACT_CMDS
	for d in $(addprefix $(MY_CHROMIUM_DL_DIR)/,$(notdir $(MY_CHROMIUM_DEB_URLS))); do \
		rm -rf $(@D)/ar && mkdir -p $(@D)/ar && (cd $(@D)/ar && ar x $$d) && \
		xzcat $(@D)/ar/data.tar.xz | tar -x -C $(@D) || exit 1; \
	done
	rm -rf $(@D)/ar
endef

# Chromium's own folder: without the Vulkan validation layer and mock
# driver (for developers), with only our languages. The libraries flat in
# deps/ (libpulse's private one and NSS's modules too), each finding the
# others next to it; Chromium finds them through its RUNPATH.
define MY_CHROMIUM_INSTALL_TARGET_CMDS
	rm -rf $(TARGET_DIR)/usr/lib/chromium
	mkdir -p $(TARGET_DIR)/usr/lib/chromium/deps $(TARGET_DIR)/usr/lib/chromium/locales
	cp -a $(@D)/usr/lib/chromium/. $(TARGET_DIR)/usr/lib/chromium/
	rm -f $(TARGET_DIR)/usr/lib/chromium/libVkLayer_khronos_validation.* \
		$(TARGET_DIR)/usr/lib/chromium/libVkICD_mock_icd.*
	rm -f $(TARGET_DIR)/usr/lib/chromium/locales/*
	for l in $(MY_CHROMIUM_LOCALES); do \
		cp -a $(@D)/usr/lib/chromium/locales/$$l*.pak $(TARGET_DIR)/usr/lib/chromium/locales/ || exit 1; \
	done
	find $(@D)/usr/lib/x86_64-linux-gnu \( -type f -o -type l \) -name 'lib*.so*' \
		-exec cp -a {} $(TARGET_DIR)/usr/lib/chromium/deps/ \;
	for f in $(TARGET_DIR)/usr/lib/chromium/deps/*.so*; do \
		[ -L $$f ] || $(HOST_DIR)/bin/patchelf --set-rpath '$$ORIGIN' $$f || exit 1; \
	done
	$(HOST_DIR)/bin/patchelf --set-rpath '$$ORIGIN:$$ORIGIN/deps' $(TARGET_DIR)/usr/lib/chromium/chromium
	$(HOST_DIR)/bin/patchelf --set-rpath '$$ORIGIN:$$ORIGIN/deps' $(TARGET_DIR)/usr/lib/chromium/chrome_crashpad_handler
	for s in 16 24 32 48 64 128 256; do \
		$(INSTALL) -D -m 0644 $(@D)/usr/share/icons/hicolor/$${s}x$${s}/apps/chromium.png \
			$(TARGET_DIR)/usr/share/icons/hicolor/$${s}x$${s}/apps/chromium.png || exit 1; \
	done
	$(INSTALL) -D -m 0755 $(BR2_EXTERNAL_MY_DISTRO_PATH)/package/my-chromium/chromium \
		$(TARGET_DIR)/usr/bin/chromium
endef

$(eval $(generic-package))
