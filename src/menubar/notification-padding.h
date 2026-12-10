/* Requires stdint.h and stddef.h. */
static inline size_t
mak4_notification_padding(const uint32_t *text, size_t count)
{
	static const uint32_t op[12] = {
		0x4ea01c09, 0x1e6b3800, 0x1e6c1001, 0x1e610800,
		0x1e64c000, 0x1e602960, 0x1e761001, 0x1e612921,
		0x1e631002, 0x1e622821, 0x1e612000, 0x1e609c2b,
	};
	size_t i, j, found = 0;

	for (i = 5; i + 12 <= count; i++) {
		if (text[i - 5] != 0x4ea01c0b || text[i - 4] != 0xaa1303e0 ||
		    (text[i - 3] & 0xfc000000) != 0x94000000 ||
		    text[i - 2] != 0xaa1703e0 ||
		    (text[i - 1] & 0xfc000000) != 0x94000000)
			continue;
		for (j = 0; j < 12 && text[i + j] == op[j]; j++)
			;
		if (j == 12) {
			if (found)
				return 0;
			found = i;
		}
	}
	return found;
}
