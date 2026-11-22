#include <CoreFoundation/CoreFoundation.h>
#include <fcntl.h>
#include <libproc.h>
#include <libkern/OSByteOrder.h>
#include <mach-o/fat.h>
#include <mach-o/loader.h>
#include <stddef.h>
#include <stdint.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include "notification-owner.h"
#include "notification-padding.h"

struct image {
	struct image *next;
	dev_t device;
	ino_t inode;
	off_t size;
	struct timespec modified;
	int matches;
};
static struct image *images;
static pthread_mutex_t images_lock = PTHREAD_MUTEX_INITIALIZER;
static unsigned image_count;

#define MATCH_NOTIFY 1
#define MATCH_CLIENT 2

static int
dylib_matches(const struct load_command *command)
{
	const struct dylib_command *dc;
	const char *name, *nul;
	size_t avail;

	if (command->cmdsize < sizeof(*dc))
		return 0;
	dc = (const void *)command;
	if (dc->dylib.name.offset < sizeof(*dc) ||
	    dc->dylib.name.offset >= command->cmdsize)
		return 0;
	name = (const char *)command + dc->dylib.name.offset;
	avail = command->cmdsize - dc->dylib.name.offset;
	nul = memchr(name, '\0', avail);
	if (!nul)
		return 0;
	return strstr(name, "/MenuBarClient.framework/") != NULL ||
	    strstr(name, "/SystemUIPlugin.framework/") != NULL;
}

static int
slice(const unsigned char *bytes, size_t size)
{
	const struct mach_header_64 *header;
	const struct load_command *command;
	const struct segment_command_64 *segment;
	const struct section_64 *section;
	size_t offset, k, text_offset = 0, text_size = 0;
	int selector = 0, client = 0, found = 0;
	unsigned i, j;

	if (size < sizeof(*header))
		return 0;
	header = (const void *)bytes;
	if (header->magic != MH_MAGIC_64 || header->cputype != CPU_TYPE_ARM64 ||
	    header->filetype != MH_EXECUTE ||
	    header->ncmds > header->sizeofcmds / sizeof(*command) ||
	    header->sizeofcmds >
	    size - sizeof(*header))
		return 0;
	offset = sizeof(*header);
	for (i = 0; i < header->ncmds; i++) {
		if (offset > sizeof(*header) + header->sizeofcmds -
		    sizeof(*command))
			return 0;
		command = (const void *)(bytes + offset);
		if (command->cmdsize < sizeof(*command) || command->cmdsize >
		    sizeof(*header) + header->sizeofcmds - offset)
			return 0;
		if ((command->cmd == LC_LOAD_DYLIB ||
		    command->cmd == LC_LOAD_WEAK_DYLIB) &&
		    dylib_matches(command))
			client = 1;
		if (command->cmd == LC_SEGMENT_64) {
			if (command->cmdsize < sizeof(*segment))
				return 0;
			segment = (const void *)command;
			if (segment->nsects > (command->cmdsize - sizeof(*segment)) /
			    sizeof(*section))
				return 0;
			section = (const void *)(segment + 1);
			for (j = 0; j < segment->nsects; j++, section++) {
				if (strncmp(section->segname, "__TEXT", 16))
					continue;
				if (strncmp(section->sectname, "__text", 16) &&
				    strncmp(section->sectname, "__objc_methname", 16))
					continue;
				if (section->offset > size || section->size >
				    size - section->offset)
					return 0;
				if (!strncmp(section->sectname, "__text", 16)) {
					text_offset = section->offset;
					text_size = section->size;
				} else {
					const char name[] = "_revealedMenuBarHeight";

					for (k = 0; k + sizeof(name) <= section->size; k++)
						if (!memcmp(bytes + section->offset + k,
						    name, sizeof(name))) {
							selector = 1;
							break;
						}
				}
			}
		}
		offset += command->cmdsize;
	}
	if (selector && text_size && !(text_offset % 4) &&
	    mak4_notification_padding((const void *)(bytes + text_offset),
	    text_size / 4) != 0)
		found |= MATCH_NOTIFY;
	if (client)
		found |= MATCH_CLIENT;
	return found;
}

static uint32_t
big32(uint32_t value)
{
	return OSSwapBigToHostInt32(value);
}

static int
matches(const unsigned char *bytes, size_t size)
{
	const struct fat_header *header;
	const struct fat_arch *arch;
	uint32_t i, count, offset, length;
	unsigned found = 0;

	if (size < sizeof(*header))
		return 0;
	header = (const void *)bytes;
	if (header->magic != FAT_CIGAM)
		return slice(bytes, size);
	count = big32(header->nfat_arch);
	if (count > (size - sizeof(*header)) / sizeof(*arch))
		return 0;
	arch = (const void *)(header + 1);
	for (i = 0; i < count; i++, arch++) {
		if (big32(arch->cputype) != CPU_TYPE_ARM64)
			continue;
		offset = big32(arch->offset);
		length = big32(arch->size);
		if (offset <= size && length <= size - offset)
			found |= (unsigned)slice(bytes + offset, length);
	}
	return (int)found;
}

static int
owner_image(const char *path)
{
	struct stat info;
	struct image *image;
	void *bytes;
	int fd, result;

	if (!path || stat(path, &info) || info.st_size <= 0 ||
	    (uintmax_t)info.st_size > SIZE_MAX)
		return 0;
	for (image = images; image; image = image->next)
		if (image->device == info.st_dev && image->inode == info.st_ino &&
		    image->size == info.st_size &&
		    image->modified.tv_sec == info.st_mtimespec.tv_sec &&
		    image->modified.tv_nsec == info.st_mtimespec.tv_nsec)
			return image->matches;
	fd = open(path, O_RDONLY | O_CLOEXEC);
	if (fd < 0)
		return 0;
	bytes = mmap(NULL, (size_t)info.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
	close(fd);
	if (bytes == MAP_FAILED)
		return 0;
	result = matches(bytes, (size_t)info.st_size);
	munmap(bytes, (size_t)info.st_size);
	image = image_count < 512 ? malloc(sizeof(*image)) : NULL;
	if (image) {
		*image = (struct image){images, info.st_dev, info.st_ino,
		    info.st_size, info.st_mtimespec, result};
		images = image;
		image_count++;
	}
	return result;
}

static int
owner_image_flags(const char *path)
{
	int result;

	pthread_mutex_lock(&images_lock);
	result = owner_image(path);
	pthread_mutex_unlock(&images_lock);
	return result;
}

int
mak4_notification_owner_image(const char *path)
{
	return (owner_image_flags(path) & MATCH_NOTIFY) != 0;
}

int
mak4_status_client_image(const char *path)
{
	return (owner_image_flags(path) & MATCH_CLIENT) != 0;
}

static void
collect_owners(CFMutableSetRef owners, int mask)
{
	struct proc_bsdinfo info;
	char path[PROC_PIDPATHINFO_MAXSIZE];
	pid_t *pids;
	CFNumberRef value;
	int bytes, count, i;

	bytes = proc_listpids(PROC_UID_ONLY, getuid(), NULL, 0);
	if (bytes <= 0)
		return;
	pids = malloc((size_t)bytes);
	if (!pids)
		return;
	count = proc_listpids(PROC_UID_ONLY, getuid(), pids, bytes) /
	    sizeof(*pids);
	for (i = 0; i < count; i++) {
		if (pids[i] <= 0 || pids[i] == getpid() ||
		    proc_pidinfo(pids[i], PROC_PIDTBSDINFO, 0, &info,
		    sizeof(info)) != sizeof(info) || info.pbi_uid != getuid() ||
		    proc_pidpath(pids[i], path, sizeof(path)) <= 0 ||
		    !(owner_image_flags(path) & mask))
			continue;
		value = CFNumberCreate(NULL, kCFNumberIntType, &pids[i]);
		if (value) {
			CFSetAddValue(owners, value);
			CFRelease(value);
		}
	}
	free(pids);
}

void
mak4_notification_owners(CFMutableSetRef owners)
{
	collect_owners(owners, MATCH_NOTIFY);
}

void
mak4_status_client_owners(CFMutableSetRef owners)
{
	collect_owners(owners, MATCH_CLIENT);
}
