#!/bin/bash

set -e

mkdir examples/build -p
cd examples/build
cmake ..
cmake --build .

python3 ../../scripts/test-server-sessions.py ./server

./server &
server_pid=$!
# Also when a check below fails: otherwise the server would keep the port.
trap 'kill $server_pid' EXIT

sleep 2s

cd ../..

bash scripts/test-server-ffmpeg.sh tcp &
tcp_pid=$!
bash scripts/test-server-ffmpeg.sh udp &
udp_pid=$!
bash scripts/test-server-ffmpeg-video.sh &
video_pid=$!

wait $tcp_pid
wait $udp_pid
wait $video_pid
