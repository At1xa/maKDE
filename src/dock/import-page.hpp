#pragma once
#include "import-page.h"

namespace importPage {
inline kern_return_t write(void **slot, void *value) {
    return import_page_write(slot, value);
}
}
