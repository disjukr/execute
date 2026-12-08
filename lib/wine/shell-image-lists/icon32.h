#ifndef EXECUTE_SHELL_ICON32_H
#define EXECUTE_SHELL_ICON32_H
#include <stddef.h>
#include <stdint.h>

/* Private decoder: exact 16/32 32-bit BI_RGB ICO DIB only. Produces
 * top-down tight premultiplied BGRA and independent stride-4 AND rows.
 * Rejected input leaves both exact-sized, disjoint outputs untouched. */
int execute_shell_icon32_decode(const uint8_t *,size_t,unsigned,
                                uint8_t *,size_t,uint8_t *,size_t);
#endif
