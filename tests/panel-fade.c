#include <ApplicationServices/ApplicationServices.h>
#include <CoreServices/CoreServices.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/dock/fade-channel.c"

static CFURLRef missioncontrol;
static CFAbsoluteTime deadline;
static unsigned long initial_fades, initial_clears, initial_applied;
static int opened, finished, failed;

static double
field(const char *text, const char *name)
{
	const char *value = strstr(text, name);

	return value ? strtod(value + strlen(name), NULL) : -1;
}

static int
status(char *text, size_t size)
{
	char path[PATH_MAX];
	FILE *file;

	if (!mak4_fade_channel_path(path, sizeof(path), "panel-fade.status"))
		return 0;
	file = fopen(path, "r");
	if (!file)
		return 0;
	if (!fgets(text, (int)size, file)) {
		fclose(file);
		return 0;
	}
	fclose(file);
	return 1;
}

static void
sample(CFRunLoopTimerRef timer, void *context)
{
	char text[512];

	(void)timer;
	(void)context;
	if (finished)
		return;
	if (status(text, sizeof(text))) {
		if (opened == 1 && field(text, " fades=") > initial_fades &&
		    field(text, " applied=") > initial_applied &&
		    field(text, " alpha=") < .99) {
			fputs(text, stdout);
			if (LSOpenCFURLRef(missioncontrol, NULL))
				failed = 1;
			opened = 2;
		} else if (opened == 2 &&
		    field(text, " clears=") > initial_clears &&
		    field(text, " alpha=") == 1) {
			fputs(text, stdout);
			finished = 1;
			opened = 0;
		}
	}
	if (CFAbsoluteTimeGetCurrent() >= deadline) {
		failed = 1;
		finished = 1;
	}
	if (finished)
		CFRunLoopStop(CFRunLoopGetMain());
}

int
main(int argc, char **argv)
{
	char text[512];
	CFRunLoopTimerRef timer;

	(void)argv;
	if (argc != 2)
		return 2;
	if (!status(text, sizeof(text)) || field(text, "active=") != 1 ||
	    field(text, " windows=") < 1 || field(text, " alpha=") != 1) {
		fputs("panel-fade: need an installed fade owner, registered "
		    "panel windows and closed Mission Control\n", stderr);
		return 2;
	}
	fputs(text, stdout);
	initial_fades = (unsigned long)field(text, " fades=");
	initial_clears = (unsigned long)field(text, " clears=");
	initial_applied = (unsigned long)field(text, " applied=");
	missioncontrol = CFURLCreateWithFileSystemPath(NULL,
	    CFSTR("/System/Applications/Mission Control.app"),
	    kCFURLPOSIXPathStyle, true);
	if (!missioncontrol)
		return 2;
	deadline = CFAbsoluteTimeGetCurrent() + 10;
	timer = CFRunLoopTimerCreate(NULL, CFAbsoluteTimeGetCurrent(), .05,
	    0, 0, sample, NULL);
	CFRunLoopAddTimer(CFRunLoopGetMain(), timer, kCFRunLoopCommonModes);
	opened = 1;
	if (LSOpenCFURLRef(missioncontrol, NULL)) {
		CFRelease(timer);
		CFRelease(missioncontrol);
		return 2;
	}
	CFRunLoopRun();
	CFRunLoopTimerInvalidate(timer);
	CFRelease(timer);
	if (opened == 1)
		LSOpenCFURLRef(missioncontrol, NULL);
	CFRelease(missioncontrol);
	printf("%s: WindowManager Mission Control fade and restore\n",
	    finished && !failed ? "PASS" : "FAIL");
	return finished && !failed ? 0 : 1;
}
