# Extended shader seed coverage

- **Extended effect controls.** The extractor used to ignore NVN control sections at least 4 KiB long, even
  when the entire section was in the local archive. It now checks the declared ranges and bounds decompression.
  In one Windows Lumber Tumble run, preparing a bounded subset of these effect shaders from the local dump
  reduced the first 4.5 seconds from 36 source compiles with the previous archive preparation to one. The bridge
  was textured at the first captured sample (+2.14 s). This is not a loading-time or frame-rate guarantee;
  texture/asset hitches remained. Existing valid seeds are not rescanned automatically.
