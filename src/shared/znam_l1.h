/* Blackfin struct work, byte offsets. Shared by znam_model.h and layer.S. */
#ifndef NAM_L1_H
#define NAM_L1_H
#define NAM_HOT     44      /* after eleven pool pointers: one scratch word */
#define NAM_CUR     48      /* 64 frames (h0,h1) (h2,dry or third activation) */
#define NAM_AOUT    560     /* 64 words (a0,a1) */
#define NAM_SKAB    816     /* 64 pairs of skip sums, channels 0 and 1 */
#define NAM_SKC     1328    /* 64 skip sums, channel 2 */
#define NAM_DRY     1584    /* 64 dry samples */
#define NAM_WIN     1712    /* packed history window, 6 bytes for each frame */
#define NAM_WCUR    (NAM_WIN+1956)  /* frame 326: the current block */
#define NAM_RINGS   4060    /* one history, 1092 bytes */
#define NAM_WORK    5152
#endif
