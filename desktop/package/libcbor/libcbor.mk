################################################################################
#
# libcbor: CBOR (RFC 8949) encoding for libfido2
#
################################################################################

LIBCBOR_VERSION = 0.15.2
LIBCBOR_SITE = $(call github,PJK,libcbor,v$(LIBCBOR_VERSION))
LIBCBOR_LICENSE = MIT
LIBCBOR_LICENSE_FILES = LICENSE.md
LIBCBOR_INSTALL_STAGING = YES
LIBCBOR_CONF_OPTS = \
	-DWITH_EXAMPLES=OFF \
	-DCMAKE_INTERPROCEDURAL_OPTIMIZATION=OFF

$(eval $(cmake-package))
