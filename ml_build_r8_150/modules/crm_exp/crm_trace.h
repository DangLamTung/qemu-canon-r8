/** Checkpoint logger, optional patches and encoder test for the CRM runs R0-R5.
 * See analysis/CRM_FAULT_FINDING_PLAN.md. */
#ifndef _crm_trace_h_
#define _crm_trace_h_

enum crm_run {
    CRM_RUN_OFF,        /* old crm_exp behaviour: HUD, hang watch */
    CRM_RUN_TRACE,      /* R0 (plain MP4) and R1 (CRM): log only */
    CRM_RUN_ENCODER,    /* R2: P1 + P2 + P3 */
    CRM_RUN_SLOTS,      /* R3: P4 */
    CRM_RUN_ALL,        /* R4: P1 + P2 + P3 + P4 */
    CRM_RUN_ALONE,      /* R5: P1 and the encoder without the recorder */
};

extern int crm_run;                 /* config crm.run, takes effect at the next start */
int  crm_trace_boot_run(void);      /* the run that was selected when the camera started */
int  crm_trace_boot(void);          /* MODULE_INIT: apply the patches of the selected run */
void crm_trace_unpatch(void);
void crm_trace_tick(void);          /* once per second: starts the logger task */
void crm_trace_stop(void);
void crm_trace_status(char *buf, int size);
void crm_trace_words(char *buf, int size);
void crm_trace_encoder_test(void);  /* R5, from the menu */

/* crm_exp.c */
void crm_log_line(const char *s);   /* appends to CRM.LOG and closes the file */

#endif
