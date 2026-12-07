#pragma once
#include "vmsys.h"
VMINT vm_create_timer(unsigned ms, void (*cb)(VMINT));
void vm_delete_timer(VMINT id);
unsigned vm_get_tick_count(void);
