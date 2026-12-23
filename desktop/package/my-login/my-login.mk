################################################################################
#
# my-login: builds login/my-login.c (login screen), login/my-power.c,
# login/my-admin.c (opens "Users and system" as root), login/my-lock.c (screen
# lock) with login/my-checkpass.c, login/my-lidd.c (laptop lid) and
# login/my-vpnctl.c (the VPN window's root part), login/my-wificert.c (the Wi-Fi
# window's: certificate files) and, since 1.7.0, login/my-guard-exec.c (starts
# the programs behind my-guard's guards), and 1.8.0 login/my-guard-exe.c
# (libmy-guard-exe.so: lets a program my-guard closed, Chromium's chromium.bin,
# find its files and start itself again), and 1.10.0 login/my-perms.c
# (changes the app permissions, root's, in /var/lib/my-distro/permissions),
# and 1.14.0 login/my-perms-prompt.c (asks for the password "my-perms ask"
# checks, on a screen of its own: an X server on another console), and 1.19.0
# login/my-secure-key.c (Ctrl+Alt+Del, read from the keyboards themselves, for
# that screen; no setuid: started at boot by S47securekey)
#
################################################################################

MY_LOGIN_VERSION = 1.0
MY_LOGIN_SITE = $(BR2_EXTERNAL_MY_DISTRO_PATH)/../login
MY_LOGIN_SITE_METHOD = local
MY_LOGIN_DEPENDENCIES = xlib_libX11 xlib_libXft xlib_libXrender xlib_libXScrnSaver \
	imlib2 libxcrypt host-pkgconf

# settings.c: the colors and wallpaper chosen in the Settings app
MY_LOGIN_SHARED = $(BR2_EXTERNAL_MY_DISTRO_PATH)/../settings
MY_LOGIN_CC = $(TARGET_CC) $(TARGET_CFLAGS) $(TARGET_LDFLAGS) -Wall -Wextra

define MY_LOGIN_BUILD_CMDS
	$(MY_LOGIN_CC) -I$(MY_LOGIN_SHARED) -o $(@D)/my-login $(@D)/my-login.c \
		$(MY_LOGIN_SHARED)/settings.c $$($(PKG_CONFIG_HOST_BINARY) --cflags --libs x11 xft xrender imlib2 libxcrypt)
	$(MY_LOGIN_CC) -o $(@D)/my-power $(@D)/my-power.c
	$(MY_LOGIN_CC) -o $(@D)/my-admin $(@D)/my-admin.c $$($(PKG_CONFIG_HOST_BINARY) --cflags --libs libxcrypt)
	$(MY_LOGIN_CC) -I$(MY_LOGIN_SHARED) -o $(@D)/my-lock $(@D)/my-lock.c \
		$(MY_LOGIN_SHARED)/settings.c $$($(PKG_CONFIG_HOST_BINARY) --cflags --libs x11 xft xrender xscrnsaver imlib2)
	$(MY_LOGIN_CC) -o $(@D)/my-checkpass $(@D)/my-checkpass.c $$($(PKG_CONFIG_HOST_BINARY) --cflags --libs libxcrypt)
	$(MY_LOGIN_CC) -o $(@D)/my-lidd $(@D)/my-lidd.c
	$(MY_LOGIN_CC) -o $(@D)/my-vpnctl $(@D)/my-vpnctl.c
	$(MY_LOGIN_CC) -o $(@D)/my-wificert $(@D)/my-wificert.c
	$(MY_LOGIN_CC) -o $(@D)/my-guard-exec $(@D)/my-guard-exec.c
	$(MY_LOGIN_CC) -o $(@D)/my-perms $(@D)/my-perms.c $$($(PKG_CONFIG_HOST_BINARY) --cflags --libs libxcrypt)
	$(MY_LOGIN_CC) -I$(MY_LOGIN_SHARED) -o $(@D)/my-perms-prompt $(@D)/my-perms-prompt.c \
		$(MY_LOGIN_SHARED)/settings.c $$($(PKG_CONFIG_HOST_BINARY) --cflags --libs x11 xft xrender)
	$(MY_LOGIN_CC) -o $(@D)/my-secure-key $(@D)/my-secure-key.c
	$(MY_LOGIN_CC) -shared -fPIC -o $(@D)/libmy-guard-exe.so $(@D)/my-guard-exe.c
endef

define MY_LOGIN_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(@D)/my-login $(TARGET_DIR)/usr/bin/my-login
	$(INSTALL) -D -m 0755 $(@D)/my-power $(TARGET_DIR)/usr/bin/my-power
	$(INSTALL) -D -m 0755 $(@D)/my-admin $(TARGET_DIR)/usr/bin/my-admin
	$(INSTALL) -D -m 0755 $(@D)/my-lock $(TARGET_DIR)/usr/bin/my-lock
	$(INSTALL) -D -m 0755 $(@D)/my-checkpass $(TARGET_DIR)/usr/bin/my-checkpass
	$(INSTALL) -D -m 0755 $(@D)/my-lidd $(TARGET_DIR)/usr/sbin/my-lidd
	$(INSTALL) -D -m 0755 $(@D)/my-vpnctl $(TARGET_DIR)/usr/bin/my-vpnctl
	$(INSTALL) -D -m 0755 $(@D)/my-wificert $(TARGET_DIR)/usr/bin/my-wificert
	$(INSTALL) -D -m 0755 $(@D)/my-perms $(TARGET_DIR)/usr/bin/my-perms
	$(INSTALL) -D -m 0755 $(@D)/my-guard-exec $(TARGET_DIR)/usr/libexec/my-guard-exec
	$(INSTALL) -D -m 0755 $(@D)/my-perms-prompt $(TARGET_DIR)/usr/libexec/my-perms-prompt
	$(INSTALL) -D -m 0755 $(@D)/my-secure-key $(TARGET_DIR)/usr/sbin/my-secure-key
	$(INSTALL) -D -m 0755 $(@D)/libmy-guard-exe.so $(TARGET_DIR)/usr/lib/libmy-guard-exe.so
endef

# setuid root, so normal users can reboot (see my-power.c), open "Users and
# system" with the root password (see my-admin.c), unlock the screen with
# their own password (see my-checkpass.c) and connect a VPN (my-vpnctl.c,
# members of netdev only) and save the certificate files of a Wi-Fi network
# (my-wificert.c, the same) and change their app permissions (my-perms.c,
# their own password to give a permission back). my-guard-exec is setgid
# my-guard (2755), set by usr/sbin/my-guard in post-fakeroot.sh: the group
# only exists from mkusers on.
define MY_LOGIN_PERMISSIONS
	/usr/bin/my-power f 4755 0 0 - - - - -
	/usr/bin/my-admin f 4755 0 0 - - - - -
	/usr/bin/my-checkpass f 4755 0 0 - - - - -
	/usr/bin/my-vpnctl f 4755 0 0 - - - - -
	/usr/bin/my-wificert f 4755 0 0 - - - - -
	/usr/bin/my-perms f 4755 0 0 - - - - -
endef

$(eval $(generic-package))
