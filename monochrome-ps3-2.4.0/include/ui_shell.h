#ifndef UI_SHELL_H
#define UI_SHELL_H

#include <stdint.h>
#include <stdbool.h>
#include "monochrome.h"

/* Render completo del shell: fondo + top bar + left rail + área central limpia */
void shell_render(int sw, int sh, long frame);

/* Manejo de entrada para navegación por zonas (retorna true si consumió la acción) */
bool shell_handle_input(InputAction act);

/* Obtener rectángulo del área central disponible para la vista activa */
void shell_get_main_area(int *x0, int *y0, int *x1, int *y1);
int  shell_get_rail_width(void);
void shell_get_transition_offset(float *ox, float *oy);

#endif /* UI_SHELL_H */
