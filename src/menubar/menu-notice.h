#ifndef MAK4_MENU_NOTICE_H
#define MAK4_MENU_NOTICE_H

/* Requires stdint.h and sys/types.h. */
struct Mak4MenuNotice {
	double end;
	uint64_t space;
	pid_t pid;
	uint8_t reveal;
	uint8_t bounds;
};

#ifdef __cplusplus
extern "C" {
#endif
int mak4_menu_notice(const char *text, struct Mak4MenuNotice *notice);
#ifdef __cplusplus
}
#endif
#endif
