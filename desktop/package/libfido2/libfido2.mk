################################################################################
#
# libfido2: FIDO2 security keys, for my-install's luks-token
#
################################################################################

LIBFIDO2_VERSION = 1.17.0
LIBFIDO2_SITE = https://developers.yubico.com/libfido2/Releases
LIBFIDO2_LICENSE = BSD-2-Clause
LIBFIDO2_LICENSE_FILES = LICENSE
LIBFIDO2_DEPENDENCIES = host-pkgconf libcbor openssl udev zlib
# No smart card readers (PC/SC), manual pages, tests
LIBFIDO2_CONF_OPTS = \
	-DBUILD_EXAMPLES=OFF \
	-DBUILD_MANPAGES=OFF \
	-DBUILD_STATIC_LIBS=OFF \
	-DBUILD_TESTS=OFF \
	-DUSE_PCSC=OFF

# It sets _FORTIFY_SOURCE=2 itself; Buildroot's compiler has set 1 already, and
# defining it twice is an error with its -pedantic-errors
define LIBFIDO2_FORTIFY
	$(SED) 's/ -D_FORTIFY_SOURCE=2/ -U_FORTIFY_SOURCE&/' $(@D)/CMakeLists.txt
endef
LIBFIDO2_POST_PATCH_HOOKS += LIBFIDO2_FORTIFY

# (making new credentials is not needed)
define LIBFIDO2_REMOVE_CRED
	rm -f $(TARGET_DIR)/usr/bin/fido2-cred
endef
LIBFIDO2_POST_INSTALL_TARGET_HOOKS += LIBFIDO2_REMOVE_CRED

$(eval $(cmake-package))
