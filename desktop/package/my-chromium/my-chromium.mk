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
# 1.7.0: the browser is /usr/lib/chromium/chromium.bin; /usr/lib/chromium/
# chromium is a small starter (chromium-launcher) that runs it, or a newer
# Chromium from the Software app (make chromium-update, my-pkg) when one is
# installed. my-version says which Debian version the image has.
#
# 1.8.0: my-guard (post-build.sh) closes chromium.bin: it moves into
# /usr/lib/chromium/.my-guard and starts only through the guarded
# /usr/bin/chromium (its "# my-guard-also:" line), with your permissions.
# It needs libmy-guard-exe.so from my-login (install-tree links it in).
#
################################################################################

include $(BR2_EXTERNAL_MY_DISTRO_PATH)/package/my-chromium/debs.mk

# (Debian's version without its revision: 156.0.8078.114)
MY_CHROMIUM_VERSION = $(firstword $(subst -, ,$(MY_CHROMIUM_DEB_VERSION)))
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

# Chromium's own folder (install-tree, which make chromium-update uses
# too), its version, and the starter in front of it
define MY_CHROMIUM_INSTALL_TARGET_CMDS
	rm -rf $(TARGET_DIR)/usr/lib/chromium
	sh $(BR2_EXTERNAL_MY_DISTRO_PATH)/package/my-chromium/install-tree $(@D) \
		$(TARGET_DIR)/usr/lib/chromium $(HOST_DIR)/bin/patchelf $(MY_CHROMIUM_LOCALES)
	echo '$(MY_CHROMIUM_DEB_VERSION)' > $(TARGET_DIR)/usr/lib/chromium/my-version
	$(INSTALL) -D -m 0755 $(BR2_EXTERNAL_MY_DISTRO_PATH)/package/my-chromium/chromium-launcher \
		$(TARGET_DIR)/usr/lib/chromium/chromium
	for s in 16 24 32 48 64 128 256; do \
		$(INSTALL) -D -m 0644 $(@D)/usr/share/icons/hicolor/$${s}x$${s}/apps/chromium.png \
			$(TARGET_DIR)/usr/share/icons/hicolor/$${s}x$${s}/apps/chromium.png || exit 1; \
	done
	$(INSTALL) -D -m 0755 $(BR2_EXTERNAL_MY_DISTRO_PATH)/package/my-chromium/chromium \
		$(TARGET_DIR)/usr/bin/chromium
endef

$(eval $(generic-package))
