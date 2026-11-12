/* Requires CoreGraphics/CoreGraphics.h and CoreText/CoreText.h.
 * Returned lines are caller-owned; NULL source selects the system font and
 * NULL color omits the foreground color attribute. */

static inline CTLineRef
mkd_text_line(CFStringRef text, CTFontRef source, CGColorRef color,
               double pixel)
{
	const void *keys[2] = { kCTFontAttributeName,
	                        kCTForegroundColorAttributeName };
	const void *vals[2];
	CTFontRef font;
	CFDictionaryRef attrs;
	CFAttributedStringRef str;
	CTLineRef line;

	if (!text)
		return NULL;
	font = !source ? CTFontCreateUIFontForLanguage(kCTFontUIFontSystem,
	                                               pixel, NULL) :
	       CTFontGetSize(source) == pixel ?
	                 (CTFontRef)CFRetain(source) :
	                 CTFontCreateCopyWithAttributes(source, pixel, NULL,
	                                                NULL);
	if (!font)
		return NULL;
	vals[0] = font;
	vals[1] = color;
	attrs = CFDictionaryCreate(NULL, keys, vals, color ? 2 : 1,
	                           &kCFTypeDictionaryKeyCallBacks,
	                           &kCFTypeDictionaryValueCallBacks);
	str = attrs ? CFAttributedStringCreate(NULL, text, attrs) : NULL;
	line = str ? CTLineCreateWithAttributedString(str) : NULL;
	if (str)
		CFRelease(str);
	if (attrs)
		CFRelease(attrs);
	CFRelease(font);
	return line;
}
