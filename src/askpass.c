#include <CoreFoundation/CoreFoundation.h>
#include <Security/AuthSession.h>
#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <unistd.h>

static int
password(CFStringRef value)
{
	CFIndex length, capacity, used = 0;
	char *bytes;
	volatile unsigned char *wipe;
	size_t offset = 0, count, output_count, i;
	ssize_t n;
	int result = 1;

	length = CFStringGetLength(value);
	capacity = CFStringGetMaximumSizeForEncoding(length,
	    kCFStringEncodingUTF8);
	if (capacity < 0 || (uintmax_t)capacity >= SIZE_MAX)
		return 1;
	count = (size_t)capacity + 1;
	bytes = malloc(count);
	if (!bytes)
		return 1;
	if (CFStringGetBytes(value, CFRangeMake(0, length),
	    kCFStringEncodingUTF8, 0, false, (UInt8 *)bytes, capacity,
	    &used) != length)
		goto done;
	bytes[used] = '\n';
	output_count = (size_t)used + 1;
	while (offset < output_count) {
		n = write(STDOUT_FILENO, bytes + offset,
		    output_count - offset);
		if (n < 0 && errno == EINTR)
			continue;
		if (n <= 0)
			goto done;
		offset += (size_t)n;
	}
	result = 0;
done:
	wipe = (volatile unsigned char *)bytes;
	for (i = 0; i < count; i++)
		wipe[i] = 0;
	free(bytes);
	return result;
}

int
main(void)
{
	CFUserNotificationRef dialog;
	CFDictionaryRef options;
	CFArrayRef fields;
	CFStringRef value;
	CFOptionFlags response;
	SessionAttributeBits attributes = 0;
	SInt32 error = 0;
	int result = 1;
	const void *keys[] = {
		kCFUserNotificationAlertHeaderKey,
		kCFUserNotificationAlertMessageKey,
		kCFUserNotificationDefaultButtonTitleKey,
		kCFUserNotificationAlternateButtonTitleKey,
		kCFUserNotificationTextFieldTitlesKey
	};
	const void *values[] = {
		CFSTR("mak4"),
		CFSTR("mak4 needs your administrator password to change "
		    "Apple’s menu bar and Dock."),
		CFSTR("OK"), CFSTR("Cancel"), NULL
	};
	const void *title = CFSTR("");

	if (SessionGetInfo(callerSecuritySession, NULL, &attributes) ||
	    !(attributes & sessionHasGraphicAccess))
		return 1;
	fields = CFArrayCreate(NULL, &title, 1, &kCFTypeArrayCallBacks);
	if (!fields)
		return 1;
	values[4] = fields;
	options = CFDictionaryCreate(NULL, keys, values, 5,
	    &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	CFRelease(fields);
	if (!options)
		return 1;
	dialog = CFUserNotificationCreate(NULL, 0,
	    kCFUserNotificationCautionAlertLevel |
	    CFUserNotificationSecureTextField(0), &error, options);
	CFRelease(options);
	if (!dialog)
		return 1;
	if (error || CFUserNotificationReceiveResponse(dialog, 0, &response)) {
		CFUserNotificationCancel(dialog);
	} else if ((response & 3) == kCFUserNotificationDefaultResponse) {
		value = CFUserNotificationGetResponseValue(dialog,
		    kCFUserNotificationTextFieldValuesKey, 0);
		if (value)
			result = password(value);
	}
	CFRelease(dialog);
	return result;
}
