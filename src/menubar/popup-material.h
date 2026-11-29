/*
 * Replace popup material construction and update with an owned backdrop
 * over KWin's blur and a solid sRGB fill (R, G, B at OPACITY).
 */
void mak4_popup_material_install(double r, double g, double b, double opacity);
/* Ensure active hooks and owned material are applied to popup windows. */
void mak4_popup_material_ensure(void);
/* Restore native popup material construction and remove every hook. */
void mak4_popup_material_remove(void);
/* Return 1 when no hooks, layers or state remain installed. */
int mak4_popup_material_clear(void);
