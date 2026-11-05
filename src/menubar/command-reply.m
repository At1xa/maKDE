#import <Foundation/Foundation.h>
#include <string.h>

#include "command-reply.h"

const char *
mak4_command_reply(const char *name, const char *text)
{
	NSMutableDictionary *replies;
	NSString *key;
	NSData *data;

	key = [@"org.mak4.reply." stringByAppendingString:
	    [NSString stringWithUTF8String:name]];
	data = [NSData dataWithBytes:text length:strlen(text) + 1];
	/* Foundation owns the bytes across pool drains and runtime replacement. */
	replies = NSThread.currentThread.threadDictionary;
	replies[key] = data;
	return data.bytes;
}
