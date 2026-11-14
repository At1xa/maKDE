#ifndef MAK4_NOTIFICATION_OWNER_H
#define MAK4_NOTIFICATION_OWNER_H

/* Requires CoreFoundation/CoreFoundation.h. */

/* Add same-user processes whose executable owns native notification padding. */
void mak4_notification_owners(CFMutableSetRef owners);
int mak4_notification_owner_image(const char *path);

#endif
