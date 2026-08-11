/*
 * Control Center modules shown with one fixed icon: that of the nearest Plasma
 * applet. Where Oxygen has no symbolic artwork for the name, KIconLoader's
 * fallbacks apply: a missing name drops its last dash-separated part, and a
 * missing -symbolic variant gives the plain icon.
 */
#include "module-icons.h"

const ModuleIcon module_icons[NMODULEICONS] = {
	/* kaccess */
	{ "accessibility", "AccessibilityShortcuts",
	    "preferences-desktop-accessibility" },
	/* KDE Connect */
	{ "airdrop", "AirDrop", "kdeconnect-tray" },
	/* Brightness and Color */
	{ "display", "Display", "brightness-high" },
	{ "hearing", "Hearing", "audio-headphones" },
	/* input-keyboard-brightness */
	{ "keyboardbrightness", "KeyboardBrightness", "input-keyboard" },
	{ "musicrecognition", "MusicRecognition", "audio-x-generic" },
	/* KScreen's preferences-desktop-display-randr */
	{ "screenmirroring", "ScreenMirroring", "preferences-desktop-display" },
	/* Window List's preferences-system-windows-actions */
	{ "stagemanager", "StageManager", "preferences-system-windows" },
	/* User Switcher */
	{ "userswitcher", "UserSwitcher", "user-identity" },
};
