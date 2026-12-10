/* Picture noise, speckle, and film-grain reduction for LG webOS TVs.
   Applies targeted TV hardware picture settings (noiseReduction, mpegNoiseReduction,
   smoothGradation, edgeEnhancer, superResolution, and high-sharpness clamping) while a
   title plays, snapshots the user's original TV settings before changing them, and
   restores them cleanly when playback ends or on the next startup after an unclean exit. */
#ifndef SB_PICCLEAN_H
#define SB_PICCLEAN_H

enum {
  PICCLEAN_IDLE = 0,
  PICCLEAN_APPLIED = 1,
  PICCLEAN_BLOCKED = 2,
  PICCLEAN_UNSUPPORTED = 3
};

const char *picclean_level(void);        /* "off", "low", "medium", "high" */
void picclean_start(void);               /* apply clean settings for active playback */
void picclean_stop(void);                /* restore TV's original picture settings */
void picclean_refresh(void);             /* re-apply after user changes noiseClean setting */
void picclean_tick(void);                /* main thread: startup restore + store persistence */
void picclean_quit(void);                /* synchronous restore on app exit */
int  picclean_state(void);               /* PICCLEAN_* status */
const char *picclean_status_text(void);  /* translated short status for Settings */

#endif
