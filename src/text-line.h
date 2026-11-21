/* Requires CoreText and CoreGraphics. Returned lines are caller-owned.
 * A NULL source selects the system font; a NULL color omits that attribute. */
#ifndef MAK4_TEXT_LINE_H
#define MAK4_TEXT_LINE_H

static inline CTLineRef
mak4_text_line(CFStringRef text, CTFontRef source, CGColorRef color,
    double pixel)
{
	const void *keys[] = {kCTFontAttributeName,
	    kCTForegroundColorAttributeName};
	const void *values[2];
	CTFontRef font;
	CFDictionaryRef attributes;
	CFAttributedStringRef string;
	CTLineRef line;

	if (!text)
		return NULL;
	font = source ? CTFontCreateCopyWithAttributes(source, pixel, NULL,
	    NULL) : CTFontCreateUIFontForLanguage(kCTFontUIFontSystem, pixel,
	    NULL);
	if (!font)
		return NULL;
	values[0] = font;
	values[1] = color;
	attributes = CFDictionaryCreate(NULL, keys, values, color ? 2 : 1,
	    &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	string = attributes ? CFAttributedStringCreate(NULL, text,
	    attributes) : NULL;
	line = string ? CTLineCreateWithAttributedString(string) : NULL;
	if (string)
		CFRelease(string);
	if (attributes)
		CFRelease(attributes);
	CFRelease(font);
	return line;
}

#endif
