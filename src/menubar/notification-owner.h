/* Requires CoreFoundation/CoreFoundation.h. */
int mkd_notification_owner_image(const char *path);
int mkd_status_client_image(const char *path);
void mkd_status_image_owners(CFMutableSetRef owners);
