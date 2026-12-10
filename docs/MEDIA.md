# Media engine roadmap

GStreamer is the planned pipeline framework for audio/video demux, decode and playback. PipeWire is the Linux audio output target. Images use dedicated decoders (libpng, libjpeg-turbo, libwebp, libavif); fonts use FreeType and HarfBuzz. Animated GIF/APNG/WebP require frame scheduling and disposal/compositing semantics.

Decoded video frames should be imported as GPU images when the platform/decoder permits; otherwise use a bounded CPU upload path. Codec availability depends on installed plugins and licensing. The current foundation detects GStreamer optionally but does not yet claim media playback.

Transport note: media content itself is delivered over the E2EE streaming fileshare (bwkm raw-IP + AES-256-GCM). Performance targets from 1.0.0 loopback: pacing window 32 chunks, sched_yield send drain, poll-based client receive; 195 KB file downloads in <1 ms loopback, byte-identical.
