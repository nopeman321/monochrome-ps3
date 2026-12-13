#ifndef UI_SHELL_H
#define UI_SHELL_H

#include <stdint.h>
#include <stdbool.h>
#include "monochrome.h"

/* Render en dos fases para Left Rail en modo overlay sin reflow del contenido */
void shell_render_backdrop(int sw, int sh, long frame);
void shell_render_rail_overlay(int sw, int sh, long frame);

/* Wrapper compatible que ejecuta backdrop + overlay */
void shell_render(int sw, int sh, long frame);

/* Manejo de entrada para navegación por zonas (retorna true si consumió la acción) */
bool shell_handle_input(InputAction act);

/* Obtener rectángulo del área central disponible para la vista activa (x0 fijo = 82) */
void shell_get_main_area(int *x0, int *y0, int *x1, int *y1);
int  shell_get_rail_width(void);
void shell_get_transition_offset(float *ox, float *oy);

/* Sub-pestaña activa de Ajustes (0: Apariencia, 1: Red y Audio, 2: Sistema) */
int  shell_get_settings_tab(void);
void shell_set_settings_tab(int tab);

#endif /* UI_SHELL_H */
