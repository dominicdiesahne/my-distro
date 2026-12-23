include $(sort $(wildcard $(BR2_EXTERNAL_MY_DISTRO_PATH)/package/*/*.mk))

# libfm and PCManFM (the file manager) are from 2016-2018. GCC 14 turned a
# warning about mixing up const pointers into an error, so turn it back into
# a warning for these two.
LIBFM_CONF_ENV += CFLAGS="$(TARGET_CFLAGS) -Wno-error=incompatible-pointer-types"
PCMANFM_CONF_ENV += CFLAGS="$(TARGET_CFLAGS) -Wno-error=incompatible-pointer-types"

# Xorg's drivers use functions of modules that Xorg loads after them
# (modesetting: libgbm, since it draws with the graphics chip in 0.9.5;
# fbdev: the fbdevhw module). Buildroot links everything with "bind now"
# (full RELRO), which wants every function found while loading, so Xorg
# found no driver and the screen stayed black. Lazy binding for these two.
XSERVER_XORG_SERVER_CONF_ENV += LDFLAGS="$(TARGET_LDFLAGS) -Wl,-z,lazy"
XDRIVER_XF86_VIDEO_FBDEV_CONF_ENV += LDFLAGS="$(TARGET_LDFLAGS) -Wl,-z,lazy"

# Mesa refuses to configure unless its C++ RTTI setting matches its LLVM's.
# Buildroot decides from BR2_PACKAGE_LLVM_RTTI, which Intel's drivers
# (0.9.7) switch on; but the build machine's LLVM (host-mesa3d, which
# compiles Intel's shaders) is built without RTTI, and an LLVM built before
# that option was on has none either. So ask each LLVM itself (when Mesa is
# configured, after LLVM is built: these are expanded only then).
HOST_MESA3D_CONF_OPTS += -Dcpp_rtti=$(if $(filter YES,$(shell \
	$(HOST_DIR)/bin/llvm-config --has-rtti 2>/dev/null)),true,false)
MESA3D_CONF_OPTS += -Dcpp_rtti=$(if $(filter YES,$(shell \
	$(STAGING_DIR)/usr/bin/llvm-config --has-rtti 2>/dev/null)),true,false)

# PrBoom (Doom, a package of the Software app) is from 2008 and defines its
# own "false" and "true", which C23 (GCC 15's default) made keywords: build
# it as C17.
PRBOOM_CONF_ENV += CFLAGS="$(TARGET_CFLAGS) -std=gnu17"

# Intel's iHD video driver (a Software app package, 1.0.0) installs into
# $libdir/dri unless told otherwise, but Buildroot's libva looks in
# /usr/lib/va (its driverdir), where the image's i965 driver is: put iHD
# there too.
INTEL_MEDIADRIVER_CONF_OPTS += -DLIBVA_DRIVERS_PATH=/usr/lib/va

# Mesa's VA-API drivers (radeonsi for AMD, virtio_gpu in VMs) went to
# $libdir/dri too, where libva never looked: AMD video decoding on the
# graphics chip didn't work. Same folder as i965 and iHD.
MESA3D_CONF_OPTS += -Dva-libs-path=/usr/lib/va

# Qt 6 (1.14.0, desktop/packages-qt6.fragment, a Software app package):
# Qt's AT-SPI bridge, so the screen reader can read Qt 6 programs. Qt
# builds it only when it finds at-spi2-core (the image's, built before);
# named, Qt's configure stops instead of leaving it out (as
# -feature-accessibility-atspi-bridge does for Qt 5).
QT6BASE_CONF_OPTS += -DFEATURE_accessibility=ON -DFEATURE_accessibility_atspi_bridge=ON

# A Qt 6 Pixeltool from qt6tools would be /usr/bin/pixeltool, the file of
# Qt 5's Pixeltool (qt5tools, also a Software app package): the two
# packages could not be installed together. Qt 6.11 leaves it out of its
# default build; should a later one build it, it goes (the Software app's
# Qt 6 program is the D-Bus Viewer).
define QT6TOOLS_REMOVE_PIXELTOOL
	rm -f $(TARGET_DIR)/usr/bin/pixeltool
endef
QT6TOOLS_POST_INSTALL_TARGET_HOOKS += QT6TOOLS_REMOVE_PIXELTOOL

# (1.19.0) Firmware of the speaker amplifiers beside the HD Audio codec
# (Cirrus CS35L41/CS35L5x, TI TAS2781/TAS2563; kernel part in
# linux-gui.fragment) and of the Realtek RT1320 SoundWire amplifier of AMD
# laptops, ~4 MB in the image (xz). Buildroot's linux-firmware has no options for
# these, so they are added to its list (the links the drivers ask for come
# from WHENCE, as for the others). One line per variable: the Makefile
# compares these lines to know when to build linux-firmware again.
LINUX_FIRMWARE_DIRS += cirrus ti/audio/tas2781 ti/audio/tas2563 ti/audio/tas257x realtek/rt1320
LINUX_FIRMWARE_ALL_LICENSE_FILES += LICENSES/LICENSE.cirrus LICENSES/LICENCE.ti-tspa LICENSES/LICENSE.rt1320
