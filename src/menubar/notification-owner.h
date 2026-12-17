/* Requires CoreFoundation/CoreFoundation.h. */
void mkd_notification_owners(CFMutableSetRef owners);
int mkd_notification_owner_image(const char *path);
void mkd_status_client_owners(CFMutableSetRef owners);
int mkd_status_client_image(const char *path);
void mkd_status_image_owners(CFMutableSetRef owners);
