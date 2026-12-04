/*
 * Own-process probe: the Dock client callback contract for app Dock menus.
 * Sends CopyAppMenu (0x17aed) and DoMenuCommandWithDisplay (0x17af6) through
 * HIServices' own MIG stubs and checks reply layout, items and action.
 */
#include <CoreFoundation/CoreFoundation.h>
#include <dlfcn.h>
#include <mach/mach.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../src/dock/app-menu.h"
#include "../src/menubar/appkit-method.h"
#include "../src/objc.h"

enum {
	POLICY_PROHIBITED = 2L,
	MOD_OPTION = 1UL << 19,
	STATE_MIXED = -1L,
	STATE_ON = 1L
};

struct Routine {
	void *implementation;
	void (*stub)(mach_msg_header_t *, mach_msg_header_t *);
	unsigned argc, descriptors;
	void *arguments;
	unsigned max_reply, pad;
};

struct Subsystem {
	void *server;
	mach_msg_id_t start, end;
	unsigned max_size, pad;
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

_Static_assert(sizeof(struct MenuCommand) == 56,
               "DoMenuCommandWithDisplay request is 56 bytes");

static id ran_title;

static void
run_imp(id self, SEL sel, id sender)
{
	id title = MSG(id, sender, "title");

	(void)self;
	(void)sel;
	mak4_assign(&ran_title, title);
}

static id
dock_menu_imp(id self, SEL sel, id application)
{
	id menu, more, item, alt, checked, mixed, indented, disabled, sub;
	SEL run_sel = sel_registerName("run:");

	(void)sel;
	(void)application;
	menu = MSG1(id, MSG(id, CLS("NSMenu"), "alloc"), "initWithTitle:", id,
	            STR(""));
	menu = MSG(id, menu, "autorelease");
	more = MSG1(id, MSG(id, CLS("NSMenu"), "alloc"), "initWithTitle:", id,
	            STR("More"));
	more = MSG(id, more, "autorelease");
	item = MSG3(id, menu, "addItemWithTitle:action:keyEquivalent:", id,
	            STR("Plain"), SEL, run_sel, id, STR(""));
	MSG1(void, item, "setTarget:", id, self);
	alt = MSG3(id, menu, "addItemWithTitle:action:keyEquivalent:", id,
	           STR("Plain Alt"), SEL, run_sel, id, STR(""));
	MSG1(void, alt, "setTarget:", id, self);
	MSG1(void, alt, "setAlternate:", BOOL, YES);
	MSG1(void, alt, "setKeyEquivalentModifierMask:", unsigned long,
	     MOD_OPTION);
	checked = MSG3(id, menu, "addItemWithTitle:action:keyEquivalent:", id,
	               STR("Checked"), SEL, run_sel, id, STR(""));
	MSG1(void, checked, "setTarget:", id, self);
	MSG1(void, checked, "setState:", long, STATE_ON);
	mixed = MSG3(id, menu, "addItemWithTitle:action:keyEquivalent:", id,
	             STR("Mixed"), SEL, run_sel, id, STR(""));
	MSG1(void, mixed, "setTarget:", id, self);
	MSG1(void, mixed, "setState:", long, STATE_MIXED);
	MSG1(void, menu, "addItem:", id,
	     MSG(id, CLS("NSMenuItem"), "separatorItem"));
	if (MSG1(BOOL, CLS("NSMenuItem"), "respondsToSelector:", SEL,
	         sel_registerName("sectionHeaderWithTitle:")))
		MSG1(void, menu, "addItem:", id,
		     MSG1(id, CLS("NSMenuItem"), "sectionHeaderWithTitle:", id,
		          STR("Section")));
	indented = MSG3(id, menu, "addItemWithTitle:action:keyEquivalent:", id,
	                STR("Indented"), SEL, run_sel, id, STR(""));
	MSG1(void, indented, "setTarget:", id, self);
	MSG1(void, indented, "setIndentationLevel:", long, 1L);
	disabled = MSG3(id, menu, "addItemWithTitle:action:keyEquivalent:", id,
	                STR("Disabled"), SEL, (SEL)0, id, STR(""));
	MSG1(void, disabled, "setEnabled:", BOOL, NO);
	item = MSG3(id, more, "addItemWithTitle:action:keyEquivalent:", id,
	            STR("Child"), SEL, run_sel, id, STR(""));
	MSG1(void, item, "setTarget:", id, self);
	sub = MSG3(id, menu, "addItemWithTitle:action:keyEquivalent:", id,
	           STR("More"), SEL, (SEL)0, id, STR(""));
	MSG1(void, sub, "setSubmenu:", id, more);
	return menu;
}

static void
require(int value, const char *message)
{
	if (!value) {
		fprintf(stderr, "dock-menu-probe: %s\n", message);
		exit(1);
	}
}

static int
str_eq(id value, const char *text)
{
	return mak4_kind(value, "NSString") &&
	       !strcmp(MSG(const char *, value, "UTF8String"), text);
}

static int
int_eq(id value, long want)
{
	return mak4_kind(value, "NSNumber") &&
	       MSG(long, value, "longValue") == want;
}

static const struct Subsystem *
client_subsystem(void)
{
	const uint32_t *code = (const uint32_t *)ptrauth_strip(
		dlsym(RTLD_DEFAULT, "CoreDockRegisterClientWithRunLoop"),
		ptrauth_key_function_pointer);
	int i;

	for (i = 0; code && i < 40; i++) {
		uint32_t adrp = code[i], add = code[i + 1];
		int64_t pages;
		const struct Subsystem *table;

		if ((adrp & 0x9F00001F) != 0x90000002 ||
		    (add & 0xFFC003FF) != 0x91000042)
			continue;
		pages = ((adrp >> 29) & 3) | (((adrp >> 5) & 0x7FFFF) << 2);
		if (pages & 0x100000)
			pages -= 0x200000;
		table = (const struct Subsystem *)((((uintptr_t)(code + i)) &
		                                    ~0xfffUL) +
		                                   ((uintptr_t)pages << 12) +
		                                   ((add >> 10) & 0xFFF));
		return table->start == 0x17ae8 && table->end == 0x17af7 ?
		               table :
		               NULL;
	}
	return NULL;
}

int
main(void)
{
	void *pool = objc_autoreleasePoolPush();
	Class cls;
	id app, probe, items, first, sub, child;
	id more_item = nil, section_item = nil, indented_item = nil;
	id alt_item = nil, mixed_item = nil, checked_item = nil;
	id sep_item = nil, disabled_item = nil;
	int (*unserialize)(const void *, uint64_t, CFTypeRef *);
	const struct Subsystem *subsystem;
	mach_msg_header_t request = { 0 };
	_Alignas(8) uint8_t reply[128] = { 0 };
	mach_msg_header_t *header = (mach_msg_header_t *)reply;
	mach_msg_ool_descriptor_t *data;
	uint32_t version, length;
	int32_t status;
	CFTypeRef decoded = NULL;
	const mach_port_t *slot;
	struct MenuCommand command = { 0 };
	unsigned long i, n;

	app = MSG(id, CLS("NSApplication"), "sharedApplication");
	cls = objc_allocateClassPair(objc_getClass("NSObject"),
	                             "DockMenuProbe", 0);
	class_addMethod(cls, sel_registerName("run:"), (IMP)run_imp,
	                "v24@0:8@16");
	class_addMethod(cls, sel_registerName("applicationDockMenu:"),
	                (IMP)dock_menu_imp, "@24@0:8@16");
	objc_registerClassPair(cls);
	probe = MSG(id, MSG(id, (id)cls, "new"), "autorelease");
	MSG1(BOOL, app, "setActivationPolicy:", long, POLICY_PROHIBITED);
	MSG1(void, app, "setDelegate:", id, probe);
	MSG(void, app, "finishLaunching");
	require(mak4_appkit_method(objc_getClass("NSApplication"),
	                           "_createDockMenu:",
	                           "^{__CFArray=}20@0:8B16", 0) != NULL,
	        "unsupported AppKit Dock menu ABI/UUID");
	require(mak4_appkit_method(
			objc_getClass("NSApplication"),
			"_sendDockMenuCommand:withTag:modifierFlags:"
			"originatingDisplay:",
			"i40@0:8I16Q20Q28i36", 0) != NULL,
	        "unsupported AppKit Dock menu command ABI/UUID");
	unserialize = (int (*)(const void *, uint64_t, CFTypeRef *))dlsym(
		RTLD_DEFAULT, "UnserializeCFType");
	subsystem = client_subsystem();
	require(subsystem && unserialize,
	        "HIServices Dock client subsystem not found");
	slot = mak4_app_menu_client_port_slot();
	require(slot != NULL, "HIServices Dock client port slot not found");
	require(mak4_app_menu_adjust_slot(0x110000000ULL, 0x10000000ULL,
	                                  0x20000000ULL) == 0x120000000ULL,
	        "ASLR shared cache slide adjustment failed");
	require(mak4_app_menu_decode_dynamic_modifiers(1) == MOD_OPTION,
	        "dynamic modifier decode failed");
	if (*slot != MACH_PORT_NULL)
		require(mak4_app_menu_take_port(getpid()) != MACH_PORT_NULL,
		        "self mak4_app_menu_take_port failed");
	request.msgh_size = sizeof(request);
	request.msgh_id = 0x17aed;
	subsystem->routine[0x17aed - 0x17ae8].stub(&request, header);
	require((header->msgh_bits & MACH_MSGH_BITS_COMPLEX) &&
	                header->msgh_size == 64 &&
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
	items = MSG(id, (id)decoded, "autorelease");
	vm_deallocate(mach_task_self(), (vm_address_t)data->address,
	              data->size);
	n = mak4_count(items);
	for (i = 0; i < n; i++) {
		id entry = mak4_at(items, i);
		id name = mak4_get(entry, "name");

		if (str_eq(name, "Plain Alt"))
			alt_item = entry;
		else if (str_eq(name, "Checked"))
			checked_item = entry;
		else if (str_eq(name, "Mixed"))
			mixed_item = entry;
		else if (int_eq(mak4_get(entry, "separator"), 1))
			sep_item = entry;
		else if (str_eq(name, "Section"))
			section_item = entry;
		else if (str_eq(name, "Indented"))
			indented_item = entry;
		else if (str_eq(name, "Disabled"))
			disabled_item = entry;
		else if (str_eq(name, "More"))
			more_item = entry;
	}
	first = n ? mak4_at(items, 0) : nil;
	require(n >= 8 && str_eq(mak4_get(first, "name"), "Plain") &&
	                int_eq(mak4_get(first, "command"), 2) &&
	                int_eq(mak4_get(first, "tag"), 0) &&
	                int_eq(mak4_get(first, "dynamic"), 2) &&
	                int_eq(mak4_get(first, "dynamic-break"), 1),
	        "plain item");
	require(alt_item && int_eq(mak4_get(alt_item, "dynamic"), 1) &&
	                int_eq(mak4_get(alt_item, "modifiers"), 10),
	        "option alternate dynamic and modifiers flags");
	require(checked_item && int_eq(mak4_get(checked_item, "mark"), 2) &&
	                mixed_item &&
	                int_eq(mak4_get(mixed_item, "mark"), 1) && sep_item &&
	                disabled_item &&
	                int_eq(mak4_get(disabled_item, "enabled"), 0),
	        "checked, mixed, separator and disabled items");
	require(indented_item && int_eq(mak4_get(indented_item, "indent"), 1),
	        "indented item");
	if (MSG1(BOOL, CLS("NSMenuItem"), "respondsToSelector:", SEL,
	         sel_registerName("sectionHeaderWithTitle:")))
		require(section_item &&
		                int_eq(mak4_get(section_item, "header"), 1),
		        "section header item serialized");
	sub = mak4_get(more_item, "sub");
	child = mak4_count(sub) ? mak4_at(sub, 0) : nil;
	require(str_eq(mak4_get(child, "name"), "Child") &&
	                mak4_get(child, "tag"),
	        "submenu item");
	command.header.msgh_size = sizeof(command);
	command.header.msgh_id = 0x17af6;
	command.ndr = NDR_record;
	command.command = 2;
	command.tag = MSG(unsigned long long, mak4_get(child, "tag"),
	                  "unsignedLongLongValue");
	command.modifiers = 0x800;
	command.display = 3;
	memset(reply, 0, sizeof(reply));
	subsystem->routine[0x17af6 - 0x17ae8].stub(&command.header, header);
	require(*(int32_t *)(reply + 32) == 0 && str_eq(ran_title, "Child"),
	        "DoMenuCommandWithDisplay did not run the submenu item");
	mak4_assign(&ran_title, nil);
	command.tag = MSG(unsigned long long, mak4_get(alt_item, "tag"),
	                  "unsignedLongLongValue");
	command.modifiers = 0x800;
	command.display = 2;
	memset(reply, 0, sizeof(reply));
	subsystem->routine[0x17af6 - 0x17ae8].stub(&command.header, header);
	require(*(int32_t *)(reply + 32) == 0 &&
	                str_eq(ran_title, "Plain Alt"),
	        "DoMenuCommandWithDisplay did not run the alternate item");
	printf("PASS: Dock client CopyAppMenu and DoMenuCommandWithDisplay "
	       "reach AppKit's Dock menu (%u bytes, %lu items)\n",
	       length, n);
	mak4_assign(&ran_title, nil);
	objc_autoreleasePoolPop(pool);
	return 0;
}
