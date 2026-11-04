#include <stddef.h>

#include "tray-grid.h"

struct TrayGridMetrics
tray_grid_metrics(int thickness, size_t count)
{
	struct TrayGridMetrics m;

	m.rows = thickness > 0 ?
	    (size_t)thickness / (TRAY_ICON + TRAY_SMALL_SPACING) : 0;
	if (m.rows > count)
		m.rows = count;
	if (!m.rows)
		m.rows = 1;
	m.columns = count / m.rows + (count % m.rows != 0);
	m.cellWidth = thickness < TRAY_ICON ? TRAY_ICON :
	    TRAY_ICON + TRAY_SMALL_SPACING * TRAY_ICON_SPACING;
	m.cellHeight = thickness / (int)m.rows;
	return m;
}
