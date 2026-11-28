#include <CoreFoundation/CoreFoundation.h>
#include <fcntl.h>
#include <libproc.h>
#include <libkern/OSByteOrder.h>
#include <mach-o/fat.h>
#include <mach-o/loader.h>
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include "notification-owner.h"
#include "notification-padding.h"

struct image { struct image *next; dev_t device; ino_t inode; off_t size; struct timespec modified; int matches; };
static struct image *images;
static pthread_mutex_t images_lock = PTHREAD_MUTEX_INITIALIZER;
static unsigned image_count;

#define MATCH_NOTIFY 1
#define MATCH_CLIENT 2

static int dylib_matches(const struct load_command *command) {
	const struct dylib_command *dc = (const void *)command;
	const char *name;
	if (command->cmdsize < sizeof(*dc) || dc->dylib.name.offset < sizeof(*dc) || dc->dylib.name.offset >= command->cmdsize) return 0;
	name = (const char *)command + dc->dylib.name.offset;
	if (!memchr(name, '\0', command->cmdsize - dc->dylib.name.offset)) return 0;
	return strstr(name, "/MenuBarClient.framework/") != NULL || strstr(name, "/SystemUIPlugin.framework/") != NULL;
}

static int slice(const unsigned char *bytes, size_t size) {
	const struct mach_header_64 *header = (const void *)bytes;
	const struct load_command *command;
	size_t offset = sizeof(*header), text_offset = 0, text_size = 0;
	int selector = 0, client = 0, found = 0;

	if (size < sizeof(*header) || header->magic != MH_MAGIC_64 || header->cputype != CPU_TYPE_ARM64 ||
	    header->filetype != MH_EXECUTE || header->ncmds > header->sizeofcmds / sizeof(*command) ||
	    header->sizeofcmds > size - sizeof(*header)) return 0;
	for (unsigned i = 0; i < header->ncmds; i++, offset += command->cmdsize) {
		if (offset > sizeof(*header) + header->sizeofcmds - sizeof(*command)) return 0;
		command = (const void *)(bytes + offset);
		if (command->cmdsize < sizeof(*command) || command->cmdsize > sizeof(*header) + header->sizeofcmds - offset) return 0;
		if ((command->cmd == LC_LOAD_DYLIB || command->cmd == LC_LOAD_WEAK_DYLIB) && dylib_matches(command)) client = 1;
		if (command->cmd == LC_SEGMENT_64) {
			const struct segment_command_64 *seg = (const void *)command;
			const struct section_64 *sec = (const void *)(seg + 1);
			if (command->cmdsize < sizeof(*seg) || seg->nsects > (command->cmdsize - sizeof(*seg)) / sizeof(*sec)) return 0;
			for (unsigned j = 0; j < seg->nsects; j++, sec++) {
				if (strncmp(sec->segname, "__TEXT", 16) ||
				    (strncmp(sec->sectname, "__text", 16) && strncmp(sec->sectname, "__objc_methname", 16))) continue;
				if (sec->offset > size || sec->size > size - sec->offset) return 0;
				if (!strncmp(sec->sectname, "__text", 16)) { text_offset = sec->offset; text_size = sec->size; }
				else {
					static const char name[] = "_revealedMenuBarHeight";
					for (size_t k = 0; k + sizeof(name) <= sec->size; k++)
						if (!memcmp(bytes + sec->offset + k, name, sizeof(name))) { selector = 1; break; }
				}
			}
		}
	}
	if (selector && text_size && !(text_offset % 4) &&
	    mak4_notification_padding((const void *)(bytes + text_offset), text_size / 4)) found |= MATCH_NOTIFY;
	return found | (client ? MATCH_CLIENT : 0);
}

static uint32_t big32(uint32_t v) { return OSSwapBigToHostInt32(v); }

static int matches(const unsigned char *bytes, size_t size) {
	const struct fat_header *header = (const void *)bytes;
	const struct fat_arch *arch;
	uint32_t count;
	unsigned found = 0;

	if (size < sizeof(*header)) return 0;
	if (header->magic != FAT_CIGAM) return slice(bytes, size);
	count = big32(header->nfat_arch);
	if (count > (size - sizeof(*header)) / sizeof(*arch)) return 0;
	arch = (const void *)(header + 1);
	for (uint32_t i = 0; i < count; i++, arch++) {
		uint32_t off = big32(arch->offset), len = big32(arch->size);
		if (big32(arch->cputype) == CPU_TYPE_ARM64 && off <= size && len <= size - off)
			found |= (unsigned)slice(bytes + off, len);
	}
	return (int)found;
}

static int owner_image(const char *path) {
	struct stat info;
	struct image *image;
	void *bytes;
	int fd, result;

	if (!path || stat(path, &info) || info.st_size <= 0 || (uintmax_t)info.st_size > SIZE_MAX) return 0;
	for (image = images; image; image = image->next)
		if (image->device == info.st_dev && image->inode == info.st_ino && image->size == info.st_size &&
		    image->modified.tv_sec == info.st_mtimespec.tv_sec && image->modified.tv_nsec == info.st_mtimespec.tv_nsec)
			return image->matches;
	if ((fd = open(path, O_RDONLY | O_CLOEXEC)) < 0) return 0;
	if (fstat(fd, &info) || info.st_size <= 0 || (uintmax_t)info.st_size > SIZE_MAX) { close(fd); return 0; }
	bytes = mmap(NULL, (size_t)info.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
	close(fd);
	if (bytes == MAP_FAILED) return 0;
	result = matches(bytes, (size_t)info.st_size);
	munmap(bytes, (size_t)info.st_size);
	if (image_count < 512 && (image = malloc(sizeof(*image)))) {
		*image = (struct image){images, info.st_dev, info.st_ino, info.st_size, info.st_mtimespec, result};
		images = image; image_count++;
	}
	return result;
}

static int owner_image_flags(const char *path) {
	int r; pthread_mutex_lock(&images_lock); r = owner_image(path); pthread_mutex_unlock(&images_lock); return r;
}

int mak4_notification_owner_image(const char *path) { return (owner_image_flags(path) & MATCH_NOTIFY) != 0; }
int mak4_status_client_image(const char *path) { return (owner_image_flags(path) & MATCH_CLIENT) != 0; }

static void collect_owners(CFMutableSetRef owners, int mask) {
	struct proc_bsdinfo info;
	char path[PROC_PIDPATHINFO_MAXSIZE];
	pid_t *pids;
	int bytes = proc_listpids(PROC_UID_ONLY, getuid(), NULL, 0), count;
	if (bytes <= 0 || !(pids = malloc((size_t)bytes))) return;
	count = proc_listpids(PROC_UID_ONLY, getuid(), pids, bytes) / (int)sizeof(*pids);
	for (int i = 0; i < count; i++) {
		CFNumberRef value;
		if (pids[i] <= 0 || pids[i] == getpid() ||
		    proc_pidinfo(pids[i], PROC_PIDTBSDINFO, 0, &info, sizeof(info)) != sizeof(info) ||
		    info.pbi_uid != getuid() || proc_pidpath(pids[i], path, sizeof(path)) <= 0 ||
		    !(owner_image_flags(path) & mask)) continue;
		if ((value = CFNumberCreate(NULL, kCFNumberIntType, &pids[i]))) { CFSetAddValue(owners, value); CFRelease(value); }
	}
	free(pids);
}

void mak4_notification_owners(CFMutableSetRef owners) { collect_owners(owners, MATCH_NOTIFY); }
void mak4_status_client_owners(CFMutableSetRef owners) { collect_owners(owners, MATCH_CLIENT); }
