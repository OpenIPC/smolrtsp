#!/bin/bash

# Plays only the video, so that the connection is closed right after its last
# frame: that frame must still arrive.

set -e

ffmpeg -nostdin -y -rtsp_transport tcp -allowed_media_types video \
    -i rtsp://localhost -vcodec copy test_video_only.h264
cmp test_video_only.h264 examples/media/video.h264

echo "Server 'video only' is ok."
