#include <CoreFoundation/CoreFoundation.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdio.h>

#include "../src/objc.h"
#include "../src/panel/task-applet.h"

extern double CACurrentMediaTime(void);

enum {
	POLICY_REGULAR = 0L,
	POLICY_PROHIBITED = 2L
};

int
main(int argc, char **argv)
{
	void *pool = objc_autoreleasePoolPush();
	id app, ws, apps, items, views, model, assets;
	double start, initialized, populated;
	unsigned long i, n;
	unsigned k;

	if (argc != 2) {
		fputs("usage: task-construction-probe ROOT\n", stderr);
		objc_autoreleasePoolPop(pool);
		return 2;
	}
	app = MSG(id, CLS("NSApplication"), "sharedApplication");
	MSG1(BOOL, app, "setActivationPolicy:", long, POLICY_PROHIBITED);
	items = MSG(id, CLS("NSMutableArray"), "array");
	views = MSG(id, CLS("NSMutableArray"), "array");
	model = MSG(id, MSG(id, CLS("NSObject"), "new"), "autorelease");
	assets = MSG1(id, STR(argv[1]), "stringByAppendingPathComponent:", id,
	              STR("assets/tasks"));
	ws = MSG(id, CLS("NSWorkspace"), "sharedWorkspace");
	apps = MSG(id, ws, "runningApplications");
	n = mak4_count(apps);
	for (i = 0; i < n; i++) {
		id ra = mak4_at(apps, i);
		id burl, url, name, entry;

		if (MSG(long, ra, "activationPolicy") != POLICY_REGULAR)
			continue;
		burl = MSG(id, ra, "bundleURL");
		if (!burl)
			continue;
		url = MSG(id, burl, "absoluteString");
		name = MSG(id, ra, "localizedName");
		entry = MSG(id, CLS("NSMutableDictionary"), "dictionary");
		mak4_put(entry, "id", url);
		mak4_put(entry, "url", url);
		mak4_put(entry, "label", name ? name : STR(""));
		mak4_put(entry, "role", STR("application"));
		mak4_put(entry, "running", mak4_boolean(1));
		mak4_put(entry, "active", mak4_boolean(0));
		MSG1(void, items, "addObject:", id, entry);
	}
	printf("items=%lu\n", mak4_count(items));
	for (k = 0; k < 3; k++) {
		id view;

		start = CACurrentMediaTime();
		view = MSG2(id, MSG(id, (id)mak4_task_applet_class(), "alloc"),
		            "initWithAssets:model:", id, assets, id, model);
		view = MSG(id, view, "autorelease");
		initialized = CACurrentMediaTime();
		MSG1(void, view, "setItems:", id, items);
		populated = CACurrentMediaTime();
		MSG1(void, views, "addObject:", id, view);
		printf("view=%u initMs=%.3f itemsMs=%.3f\n", k,
		       (initialized - start) * 1000,
		       (populated - initialized) * 1000);
	}
	objc_autoreleasePoolPop(pool);
	return 0;
}
