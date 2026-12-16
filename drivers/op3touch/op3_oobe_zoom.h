#ifndef OP3_OOBE_ZOOM_H
#define OP3_OOBE_ZOOM_H

/* Preserve the navigation bar below the footer. Scale the footer vertically
 * and zoom each of its two halves about its center. */
#define OP3_ZOOM_FB_BASE       0x83800000
#define OP3_ZOOM_SCANOUT_BASE  0x83400000
#define OP3_ZOOM_RES_BYTES     0x01400000
#define OP3_ZOOM_FB_STRIDE     5760
#define OP3_ZOOM_WIDTH        720
#define OP3_ZOOM_HEIGHT       1280
#define OP3_ZOOM_STRIDE       2944
#define OP3_ZOOM_FOOTER_FIRST 1228
#define OP3_ZOOM_FOOTER_OUT   1184
#define OP3_ZOOM_FOOTER_END   1256

#endif
