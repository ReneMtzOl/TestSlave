#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include "pmic.h"
#include "sensors.h"

LOG_MODULE_REGISTER(pmic, LOG_LEVEL_INF);

#define ADDR          0x74
#define BOOST_VOUT    0x22
#define BOOST_VOUTSEL 0x23
#define BOOST_OPER    0x24
#define BOOST_STATUS0 0x34
#define ADC_TASK      0x90
#define ADC_CONFIG    0x91
#define ADC_VBAT      0x96
#define ADC_VOUT      0x99

static int adc_once(uint8_t mode, uint8_t result_reg, uint8_t *raw)
{
	int rc = sensors_reg_write(ADDR, ADC_CONFIG, mode);

	rc |= sensors_reg_write(ADDR, ADC_TASK, 1);
	k_busy_wait(300);                                  /* one instant conversion ~100 us */
	rc |= sensors_reg_read(ADDR, result_reg, raw);
	return rc;
}

int pmic_read(struct pmic_state *st)
{
	uint8_t vb = 0, vo = 0, s = 0;
	int rc = adc_once(0, ADC_VBAT, &vb);

	rc |= adc_once(4, ADC_VOUT, &vo);
	rc |= sensors_reg_read(ADDR, BOOST_STATUS0, &s);
	if (rc) {
		return rc;
	}
	st->vbat_mv = (vb * 3200) / 256;
	st->vout_mv = 1800 + (vo * 1500) / 256;
	st->status = s & 7;
	return 0;
}

const char *pmic_mode_short(uint8_t status)
{
	switch (status & 7) {
	case 0: return "HP";
	case 1: return "LP";
	case 2: return "ULP";
	case 3: return "PASS";
	case 4: return "DPS";
	default: return "?";
	}
}

int pmic_set_boost_mode(uint8_t mode)
{
	return sensors_reg_update(ADDR, BOOST_OPER, 0x07, mode);
}

int pmic_set_vout_mv(int mv)
{
	if (mv < 1800 || mv > 3300) {
		return -EINVAL;
	}
	int rc = sensors_reg_write(ADDR, BOOST_VOUT, (mv - 1800 + 25) / 50);

	rc |= sensors_reg_write(ADDR, BOOST_VOUTSEL, 1);
	return rc;
}

/*
 * Minimum battery voltage the boost is allowed to pull the battery down to
 * (BOOST_VBATMINL/H, 0.65 V + 50 mV * idx). Meant as an under-voltage floor for a
 * 2-cell pack: below it the boost should stop drawing from the battery.
 */
int pmic_set_vbatmin_mv(int mv)
{
	if (mv < 650 || mv > 3150) {
		return -EINVAL;
	}
	uint8_t idx = (mv - 650 + 25) / 50;
	int rc = sensors_reg_write(ADDR, 0x2E, 3);          /* VBATSEL: thresholds under SW control */

	rc |= sensors_reg_write(ADDR, 0x2F, idx);           /* VBATMINL */
	rc |= sensors_reg_write(ADDR, 0x30, idx);           /* VBATMINH */
	rc |= sensors_reg_write(ADDR, 0x2A, 0x10);          /* CTRLSET: VOUTMIN comparator selects VBATMIN */
	return rc;
}

/*
 * Give the boost thresholds, output voltage and mode back to the hardware defaults:
 * VOUTSEL = 0 (VSET pin), VBATSEL = 0 (factory thresholds), VOUTMIN/VBATMIN link cleared, mode auto.
 * Registers are volatile anyway: a PMIC power cycle (remove the supply) does the same.
 */
int pmic_restore_defaults(void)
{
	int rc = sensors_reg_write(ADDR, BOOST_VOUTSEL, 0);

	rc |= sensors_reg_write(ADDR, 0x2E, 0);             /* VBATSEL */
	rc |= sensors_reg_write(ADDR, 0x2B, 0x10);          /* CTRLCLR: drop VOUTMIN -> VBATMIN select */
	rc |= pmic_set_boost_mode(0);
	return rc;
}

static atomic_t hp_holders;

void pmic_hp_acquire(void)
{
	if (atomic_inc(&hp_holders) == 0) {
		pmic_set_boost_mode(1);
		k_msleep(CONFIG_NPM_HP_HEAD_MS);
	}
}

void pmic_hp_release(void)
{
	if (atomic_dec(&hp_holders) == 1) {
		k_msleep(CONFIG_NPM_HP_TAIL_MS);
		pmic_set_boost_mode(0);
	}
}

int pmic_apply_config(void)
{
	int rc = 0;
	struct pmic_state st;

#if CONFIG_NPM_VBATMIN_MV != 0
	rc |= pmic_set_vbatmin_mv(CONFIG_NPM_VBATMIN_MV);
	LOG_INF("boost VBATMIN set to %d mV", CONFIG_NPM_VBATMIN_MV);
#endif
#if CONFIG_NPM_BOOST_MODE != 0
	rc |= pmic_set_boost_mode(CONFIG_NPM_BOOST_MODE - 1);
	LOG_INF("boost mode forced: %d (0 auto, 1 hp, 2 lp, 3 pass, 4 nohp)", CONFIG_NPM_BOOST_MODE - 1);
#endif
#if CONFIG_NPM_VOUT_MV != 0
	rc |= pmic_set_vout_mv(CONFIG_NPM_VOUT_MV);
	LOG_INF("boost VOUT set to %d mV", CONFIG_NPM_VOUT_MV);
#endif
	if (pmic_read(&st) == 0) {
		LOG_INF("nPM2100: VBAT %d mV, VOUT %d mV, boost %s", st.vbat_mv, st.vout_mv,
			pmic_mode_short(st.status));
	} else {
		LOG_WRN("nPM2100 not answering at 0x74");
	}
	return rc;
}
