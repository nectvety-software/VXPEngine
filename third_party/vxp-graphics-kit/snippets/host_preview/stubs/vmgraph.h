#pragma once
#include "vmsys.h"
VMINT vm_graphic_create_layer(int x, int y, int w, int h, int key);
void* vm_graphic_get_layer_buffer(VMINT h);
void vm_graphic_flush_layer(VMINT* layers, int n);
void vm_graphic_delete_layer(VMINT h);
