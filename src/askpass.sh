#!/bin/bash
# sudo's askpass program for mak4 (SUDO_ASKPASS): the administrator password, asked in a
# macOS dialog. mak4-root (src/root.c) then keeps the rights for 30 minutes of use.
exec /usr/bin/osascript \
  -e 'display dialog "mak4 needs your administrator password to change Apple’s menu bar and Dock." default answer "" with hidden answer with title "mak4" with icon caution buttons {"Cancel", "OK"} default button "OK"' \
  -e 'text returned of result' 2>/dev/null
