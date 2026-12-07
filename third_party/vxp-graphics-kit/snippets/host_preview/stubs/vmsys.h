/* Stub MRE API cho bản chạy thử trên PC (không dùng khi build ARM). */
#pragma once
#include <stdint.h>
typedef int VMINT; typedef unsigned short VMUINT16; typedef unsigned int VMUINT;
#define VM_MSG_CREATE 4
#define VM_MSG_ACTIVE 5
#define VM_MSG_INACTIVE 6
#define VM_MSG_PAINT 3
#define VM_MSG_QUIT 2
void vm_exit_app(void);
void vm_reg_sysevt_callback(void (*)(VMINT, VMINT));
void vm_reg_keyboard_callback(void (*)(VMINT, VMINT));
void vm_reg_pen_callback(void (*)(VMINT, VMINT, VMINT));
