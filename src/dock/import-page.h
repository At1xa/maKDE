/*
 * Requires mach/mach.h. Redirects a read-only import slot to value by
 * patching its auth stub; passing the slot's original value restores it.
 */
kern_return_t import_page_write(void **slot, void *value);
void **import_page_find_slot(void *target);
kern_return_t import_page_redirect(void **slot, void *replacement,
                                   void **saved_out);
