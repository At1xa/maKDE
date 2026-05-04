#ifndef MAK4_MENU_NOTICE_H
#define MAK4_MENU_NOTICE_H

/* Requires sys/types.h. */
struct Mak4MenuNotice {
	double end;
	pid_t pid;
};

#ifdef __cplusplus
extern "C" {
#endif
int mak4_menu_notice(const char *text, struct Mak4MenuNotice *notice);
#ifdef __cplusplus
}
#endif
#endif
