#include <ApplicationServices/ApplicationServices.h>
#include <dispatch/dispatch.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "menu-actions.h"

struct mak4_menu_actions {
	pthread_mutex_t lock;
	dispatch_queue_t queue;
	dispatch_group_t work;
	AXUIElementRef pressed;
	uint64_t generation;
	int sent;
};

struct mak4_menu_actions *mak4_menu_actions_create(dispatch_queue_t queue) {
	struct mak4_menu_actions *a = calloc(1, sizeof(*a));
	if (!a) return NULL;
	if (pthread_mutex_init(&a->lock, NULL)) { free(a); return NULL; }
	if (queue) { a->queue = queue; dispatch_retain(a->queue); }
	else a->queue = dispatch_queue_create("org.mak4.menu-actions",
	    dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_USER_INTERACTIVE, 0));
	a->work = dispatch_group_create();
	return a;
}

void mak4_menu_actions_cancel(struct mak4_menu_actions *a) {
	AXUIElementRef pressed;
	int sent;
	if (!a) return;
	pthread_mutex_lock(&a->lock);
	a->generation++;
	pressed = a->pressed; sent = a->sent;
	a->pressed = NULL; a->sent = 0;
	pthread_mutex_unlock(&a->lock);
	if (!pressed) return;
	if (!sent) { CFRelease(pressed); return; }
	dispatch_group_async(a->work, a->queue, ^{
		CFTypeRef children = NULL;
		CFIndex i;
		if (!AXUIElementCopyAttributeValue(pressed, kAXChildrenAttribute, &children) &&
		    children && CFGetTypeID(children) == CFArrayGetTypeID())
			for (i = 0; i < CFArrayGetCount(children); i++)
				AXUIElementPerformAction((AXUIElementRef)CFArrayGetValueAtIndex(children, i), kAXCancelAction);
		if (children) CFRelease(children);
		CFRelease(pressed);
	});
}

void mak4_menu_actions_press(struct mak4_menu_actions *a, AXUIElementRef element) {
	uint64_t generation;
	if (!a || !element) return;
	mak4_menu_actions_cancel(a);
	pthread_mutex_lock(&a->lock);
	a->pressed = (AXUIElementRef)CFRetain(element);
	generation = a->generation;
	pthread_mutex_unlock(&a->lock);
	CFRetain(element);
	dispatch_group_async(a->work, a->queue, ^{
		AXError result;
		int send;
		pthread_mutex_lock(&a->lock);
		send = generation == a->generation;
		if (send) a->sent = 1;
		pthread_mutex_unlock(&a->lock);
		if (send) {
			AXUIElementSetMessagingTimeout(element, 1.0);
			if ((result = AXUIElementPerformAction(element, kAXPressAction)))
				fprintf(stderr, "Global menu accessibility press failed: %d\n", result);
		}
		CFRelease(element);
	});
}

int mak4_menu_actions_wait(struct mak4_menu_actions *a, dispatch_time_t deadline) {
	return !a || !dispatch_group_wait(a->work, deadline);
}

void mak4_menu_actions_free(struct mak4_menu_actions *a) {
	if (!a) return;
	mak4_menu_actions_cancel(a);
	dispatch_group_notify(a->work, a->queue, ^{
		dispatch_release(a->work); dispatch_release(a->queue);
		pthread_mutex_destroy(&a->lock); free(a);
	});
}
