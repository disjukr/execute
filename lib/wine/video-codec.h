/* Shared by Media Foundation and D3D11 in an AMD64 guest.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef EXECUTE_VIDEO_CODEC_H
#define EXECUTE_VIDEO_CODEC_H
#include "../process/process-services.h"

unsigned GuiRequest(HWND,unsigned,unsigned,const void *);

enum video_command {
    VIDEO_SUPPORTED, VIDEO_OPEN_ENCODER, VIDEO_OPEN_DECODER, VIDEO_ENCODE,
    VIDEO_GET_PACKET, VIDEO_DECODE, VIDEO_GET_FRAME, VIDEO_CLOSE, VIDEO_DROP_FRAME, VIDEO_UPLOAD_PLANE,
    VIDEO_PROCESS_BLT
};
enum video_codec { VIDEO_AVC=1, VIDEO_VP9, VIDEO_AV1, VIDEO_HEVC };
enum video_flag { VIDEO_KEY_FRAME=1, VIDEO_QUERY_ENCODER=1, VIDEO_CBR=2 };

struct video_request {
    UINT handle,codec,width,height;
    UINT profile,level,bitrate,rate,scale;
    UINT flags,length,resource;
    INT64 timestamp; /* microseconds for encoding, surface serial for decoding */
    void *data;
};
_Static_assert(sizeof(struct video_request)==64,"video request layout");

static inline UINT video_request(enum video_command command,struct video_request *request)
{
    return GuiRequest(NULL,GUI_VIDEO_CODEC,command,(unsigned *)request);
}
static inline void video_close(UINT handle)
{
    if (handle) video_request(VIDEO_CLOSE,&(struct video_request){.handle=handle});
}
#endif
