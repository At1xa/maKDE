/*
 * Where panel popups go, as libplasma 6.8.2 places an applet popup
 * (TransientPlacementHelper::popupRect): content centred on the applet,
 * its panel-side edge on the panel's popup edge, slid inside the screen
 * less the system tray's margin.
 */
#include <CoreGraphics/CGGeometry.h>
#include <math.h>

#include "popup-place.h"

CGPoint
popup_place(CGRect slot, double edge, CGRect screen, CGSize size,
    struct PopupMargin margin, double spacing)
{
	CGPoint p;
	double width, x;
	int toppanel;

	toppanel = CGRectGetMidY(slot) >= CGRectGetMidY(screen);
	width = size.width - margin.left - margin.right;
	x = round(CGRectGetMidX(slot) - width / 2);
	if (x + width > CGRectGetMaxX(screen) - spacing)
		x = CGRectGetMaxX(screen) - spacing - width;
	if (x < CGRectGetMinX(screen) + spacing)
		x = CGRectGetMinX(screen) + spacing;
	p.x = x - margin.left;
	p.y = popup_edge_top(edge, toppanel, size.height,
	    toppanel ? margin.top : margin.bottom);
	return p;
}
