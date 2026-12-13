#ifndef MONOCHROME_UI_H
#define MONOCHROME_UI_H

#include "monochrome.h"

void        ui_init(void);
void        ui_shutdown(void);
void        ui_render_splash(void);
void        ui_handle_input(InputAction act);
void        ui_render(long frame);
const char *ui_get_active_section_name(void);
bool        ui_should_exit(void);
void        ui_request_session_gate(void);
bool        ui_consume_session_gate_request(void);

#endif /* MONOCHROME_UI_H */
