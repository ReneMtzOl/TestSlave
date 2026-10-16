#ifndef UI_H_
#define UI_H_

#include <stdbool.h>
#include "sensors.h"
#include "ssd168x.h"

int  ui_init(void);
void ui_set_rotation(int quarter_turns);      /* 0..3 */
int  ui_set_panel(int w, int h);              /* change panel geometry at run time */
void ui_draw_frame(void);                     /* edge frame + diagonals: reveals real panel geometry */
void ui_set_orientation(int rot_quarter_turns, bool mirror);
void ui_set_circle(int diameter, int dx_native, int dy_native);   /* panel-native offsets */
void ui_show_guide(bool on);                  /* draw the visible-circle outline */
void ui_draw_dashboard(const struct sensor_data *d);
void ui_set_pmic(int vbat_mv, const char *boost_mode);   /* shown on the bottom row */
void ui_set_refresh_pmic_mode(int m);          /* during each refresh: 0 leave PMIC alone, 1 force boost HP, 2 force pass-through */
int  ui_get_refresh_pmic_mode(void);
void ui_set_banner(const char *text);          /* replaces the PIR counter row; NULL clears */
void ui_draw_message(const char *title, const char *line2, const char *line3);   /* full-screen notice */
void ui_draw_test_pattern(int step);              /* checkerboard/bars used by chirp tests */
int  ui_present(bool force_full);                 /* partial refresh, full every N; panel to sleep after */
int  ui_present_mode(enum eink_refresh mode, bool sleep_after);

#endif
