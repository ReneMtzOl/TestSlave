/* nPM2100 PMIC (U1, I2C 0x74): battery/output readout and boost configuration. */
#ifndef PMIC_H_
#define PMIC_H_

#include <stdint.h>

struct pmic_state {
	int vbat_mv;
	int vout_mv;
	uint8_t status;          /* BOOST_STATUS0 (0 HP, 1 LP, 2 ULP, 3 PASS, 4 DPS) */
};

int  pmic_read(struct pmic_state *st);
const char *pmic_mode_short(uint8_t status);      /* "HP" "LP" "ULP" "PASS" "DPS" */
int  pmic_set_boost_mode(uint8_t mode);            /* 0 auto, 1 hp, 2 lp, 3 pass, 4 nohp */
int  pmic_set_vout_mv(int mv);                     /* 1800..3300, steps of 50 mV (software-selected) */
int  pmic_set_vbatmin_mv(int mv);                  /* 650..3150: floor for the battery (2S protection) */
int  pmic_restore_defaults(void);                  /* back to hardware-default boost settings */
/* Hold the boost in HP for a whole active period (sensors + refresh); nestable. The mode change is
 * given NPM_HP_HEAD_MS before the load starts and NPM_HP_TAIL_MS after it ends. */
void pmic_hp_acquire(void);
void pmic_hp_release(void);
int  pmic_apply_config(void);                    /* Kconfig defaults at boot */

#endif
