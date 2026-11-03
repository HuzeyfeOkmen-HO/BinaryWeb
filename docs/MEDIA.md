# Media engine roadmap

GStreamer is the planned pipeline framework for audio/video demux, decode and playback. PipeWire is the Linux audio output target. Images use dedicated decoders (libpng, libjpeg-turbo, libwebp, libavif); fonts use FreeType and HarfBuzz. Animated GIF/APNG/WebP require frame scheduling and disposal/compositing semantics.

Decoded video frames should be imported as GPU images when the platform/decoder permits; otherwise use a bounded CPU upload path. Codec availability depends on installed plugins and licensing. The current foundation detects GStreamer optionally but does not yet claim media playback.
