/*
 * Own-process probe: the Dock client callback contract for app Dock menus.
 * Sends CopyAppMenu (0x17aed) and DoMenuCommandWithDisplay (0x17af6) through
 * HIServices' own MIG stubs and checks reply layout, items and action.
 */
#import <AppKit/AppKit.h>
#import <objc/runtime.h>
#include <dlfcn.h>
#include <mach/mach.h>
#include <ptrauth.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../src/dock/app-menu.h"
#include "../src/menubar/appkit-method.h"

@interface DockMenuProbe : NSObject <NSApplicationDelegate>
@property(copy) NSString *ran;
@end

@implementation DockMenuProbe
- (void)run:(NSMenuItem *)sender { self.ran = sender.title; }

- (NSMenu *)applicationDockMenu:(NSApplication *)application
{
	NSMenu *menu = [[NSMenu alloc] initWithTitle:@""];
	NSMenu *more = [[NSMenu alloc] initWithTitle:@"More"];
	NSMenuItem *checked, *mixed, *indented, *alt;

	(void)application;
	[menu addItemWithTitle:@"Plain" action:@selector(run:)
	    keyEquivalent:@""].target = self;
	alt = [menu addItemWithTitle:@"Plain Alt" action:@selector(run:)
	    keyEquivalent:@""];
	alt.target = self;
	alt.alternate = YES;
	alt.keyEquivalentModifierMask = NSEventModifierFlagOption;
	checked = [menu addItemWithTitle:@"Checked" action:@selector(run:)
	    keyEquivalent:@""];
	checked.target = self;
	checked.state = NSControlStateValueOn;
	mixed = [menu addItemWithTitle:@"Mixed" action:@selector(run:)
	    keyEquivalent:@""];
	mixed.target = self;
	mixed.state = NSControlStateValueMixed;
	[menu addItem:NSMenuItem.separatorItem];
	if ([NSMenuItem respondsToSelector:@selector(sectionHeaderWithTitle:)])
		[menu addItem:[NSMenuItem sectionHeaderWithTitle:@"Section"]];
	indented = [menu addItemWithTitle:@"Indented" action:@selector(run:)
	    keyEquivalent:@""];
	indented.target = self;
	indented.indentationLevel = 1;
	[menu addItemWithTitle:@"Disabled" action:nil
	    keyEquivalent:@""].enabled = NO;
	[more addItemWithTitle:@"Child" action:@selector(run:)
	    keyEquivalent:@""].target = self;
	[menu addItemWithTitle:@"More" action:nil keyEquivalent:@""].submenu =
	    more;
	return menu;
}
@end

struct Routine {
	void *implementation;
	void (*stub)(mach_msg_header_t *, mach_msg_header_t *);
	unsigned argc, descriptors;
	void *arguments;
	unsigned maxReply, pad;
};

struct Subsystem {
	void *server;
	mach_msg_id_t start, end;
	unsigned maxSize, pad;
	void *reserved;
	struct Routine routine[16];
};

#pragma pack(push, 4)
struct MenuCommand {
	mach_msg_header_t header;
	NDR_record_t ndr;
	uint32_t command;
	uint64_t tag;
	uint32_t modifiers;
	uint32_t window;
	int32_t display;
};
#pragma pack(pop)

_Static_assert(sizeof(struct MenuCommand) == 56, "DoMenuCommandWithDisplay request is 56 bytes");

static void
require(int value, const char *message)
{
	if (!value) {
		fprintf(stderr, "dock-menu-probe: %s\n", message);
		exit(1);
	}
}

static const struct Subsystem *
clientSubsystem(void)
{
	const uint32_t *code = (const uint32_t *)ptrauth_strip(
	    dlsym(RTLD_DEFAULT, "CoreDockRegisterClientWithRunLoop"),
	    ptrauth_key_function_pointer);
	int i;

	for (i = 0; code && i < 40; i++) {
		uint32_t adrp = code[i], add = code[i + 1];
		int64_t pages;
		const struct Subsystem *table;

		if ((adrp & 0x9F00001F) != 0x90000002 || (add & 0xFFC003FF) != 0x91000042)
			continue;
		pages = ((adrp >> 29) & 3) | (((adrp >> 5) & 0x7FFFF) << 2);
		if (pages & 0x100000)
			pages -= 0x200000;
		table = (const struct Subsystem *)((((uintptr_t)(code + i)) & ~0xfffUL) +
		    ((uintptr_t)pages << 12) + ((add >> 10) & 0xFFF));
		return table->start == 0x17ae8 && table->end == 0x17af7 ? table : NULL;
	}
	return NULL;
}

int
main(void)
{
	@autoreleasepool {
		NSApplication *app = [NSApplication sharedApplication];
		DockMenuProbe *probe = [DockMenuProbe new];
		int (*unserialize)(const void *, uint64_t, CFTypeRef *);
		const struct Subsystem *subsystem;
		mach_msg_header_t request = {0};
		_Alignas(8) uint8_t reply[128] = {0};
		mach_msg_header_t *header = (mach_msg_header_t *)reply;
		mach_msg_ool_descriptor_t *data;
		uint32_t version, length;
		int32_t status;
		CFTypeRef decoded = NULL;
		NSArray *items;
		NSDictionary *child, *moreItem = nil, *sectionItem = nil;
		NSDictionary *indentedItem = nil, *altItem = nil, *mixedItem = nil;
		NSDictionary *checkedItem = nil, *sepItem = nil, *disabledItem = nil;
		const mach_port_t *slot;
		struct MenuCommand command = {0};

		app.activationPolicy = NSApplicationActivationPolicyProhibited;
		app.delegate = probe;
		[app finishLaunching];
		require(mak4_appkit_method(NSApplication.class, "_createDockMenu:",
		    "^{__CFArray=}20@0:8B16", 0) != NULL, "unsupported AppKit Dock menu ABI/UUID");
		require(mak4_appkit_method(NSApplication.class,
		    "_sendDockMenuCommand:withTag:modifierFlags:originatingDisplay:",
		    "i40@0:8I16Q20Q28i36", 0) != NULL,
		    "unsupported AppKit Dock menu command ABI/UUID");
		unserialize = (int (*)(const void *, uint64_t, CFTypeRef *))
		    dlsym(RTLD_DEFAULT, "UnserializeCFType");
		subsystem = clientSubsystem();
		require(subsystem && unserialize, "HIServices Dock client subsystem not found");
		slot = mak4_app_menu_client_port_slot();
		require(slot != NULL,
		    "HIServices Dock client port slot not found");
		require(mak4_app_menu_adjust_slot(0x110000000ULL,
		    0x10000000ULL, 0x20000000ULL) == 0x120000000ULL,
		    "ASLR shared cache slide adjustment failed");
		require(mak4_app_menu_decode_dynamic_modifiers(1) ==
		    NSEventModifierFlagOption,
		    "dynamic modifier decode failed");
		if (*slot != MACH_PORT_NULL)
			require(mak4_app_menu_take_port(getpid()) != MACH_PORT_NULL,
			    "self mak4_app_menu_take_port failed");

		request.msgh_size = sizeof(request);
		request.msgh_id = 0x17aed;
		subsystem->routine[0x17aed - 0x17ae8].stub(&request, header);
		require((header->msgh_bits & MACH_MSGH_BITS_COMPLEX) && header->msgh_size == 64 &&
		    *(uint32_t *)(reply + 24) == 1,
		    "CopyAppMenu reply is not one out-of-line descriptor");
		data = (mach_msg_ool_descriptor_t *)(reply + 28);
		version = *(uint32_t *)(reply + 0x34);
		length = *(uint32_t *)(reply + 0x38);
		status = *(int32_t *)(reply + 0x3c);
		require(version == 1 && status == 0 && length == data->size,
		    "CopyAppMenu reply fields");
		require(!unserialize(data->address, length, &decoded) && decoded,
		    "CopyAppMenu payload does not unserialize");
		items = CFBridgingRelease(decoded);
		vm_deallocate(mach_task_self(), (vm_address_t)data->address, data->size);
		for (NSDictionary *entry in items) {
			NSString *name = entry[@"name"];
			if ([name isEqual:@"Plain Alt"])
				altItem = entry;
			else if ([name isEqual:@"Checked"])
				checkedItem = entry;
			else if ([name isEqual:@"Mixed"])
				mixedItem = entry;
			else if ([entry[@"separator"] isEqual:@1])
				sepItem = entry;
			else if ([name isEqual:@"Section"])
				sectionItem = entry;
			else if ([name isEqual:@"Indented"])
				indentedItem = entry;
			else if ([name isEqual:@"Disabled"])
				disabledItem = entry;
			else if ([name isEqual:@"More"])
				moreItem = entry;
		}
		require(items.count >= 8 && [items[0][@"name"] isEqual:@"Plain"] &&
		    [items[0][@"command"] isEqual:@2] && [items[0][@"tag"] isEqual:@0] &&
		    [items[0][@"dynamic"] isEqual:@2] && [items[0][@"dynamic-break"] isEqual:@1],
		    "plain item");
		require(altItem && [altItem[@"dynamic"] isEqual:@1] &&
		    [altItem[@"modifiers"] isEqual:@10],
		    "option alternate dynamic and modifiers flags");
		require(checkedItem && [checkedItem[@"mark"] isEqual:@2] &&
		    mixedItem && [mixedItem[@"mark"] isEqual:@1] &&
		    sepItem && disabledItem && [disabledItem[@"enabled"] isEqual:@0],
		    "checked, mixed, separator and disabled items");
		require(indentedItem && [indentedItem[@"indent"] isEqual:@1], "indented item");
		if ([NSMenuItem respondsToSelector:@selector(sectionHeaderWithTitle:)])
			require(sectionItem && [sectionItem[@"header"] isEqual:@1],
			    "section header item serialized");
		child = [moreItem[@"sub"] firstObject];
		require([child[@"name"] isEqual:@"Child"] && child[@"tag"], "submenu item");

		command.header.msgh_size = sizeof(command);
		command.header.msgh_id = 0x17af6;
		command.ndr = NDR_record;
		command.command = 2;
		command.tag = [child[@"tag"] unsignedLongLongValue];
		command.modifiers = 0x800;
		command.display = 3;
		memset(reply, 0, sizeof(reply));
		subsystem->routine[0x17af6 - 0x17ae8].stub(&command.header, header);
		require(*(int32_t *)(reply + 32) == 0 && [probe.ran isEqual:@"Child"],
		    "DoMenuCommandWithDisplay did not run the submenu item");
		probe.ran = nil;
		command.tag = [altItem[@"tag"] unsignedLongLongValue];
		command.modifiers = 0x800;
		command.display = 2;
		memset(reply, 0, sizeof(reply));
		subsystem->routine[0x17af6 - 0x17ae8].stub(&command.header, header);
		require(*(int32_t *)(reply + 32) == 0 && [probe.ran isEqual:@"Plain Alt"],
		    "DoMenuCommandWithDisplay did not run the alternate item");
		printf("PASS: Dock client CopyAppMenu and DoMenuCommandWithDisplay reach "
		    "AppKit's Dock menu (%u bytes, %lu items)\n", length, (unsigned long)items.count);
	}
	return 0;
}
