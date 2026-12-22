# Meridian frame pacing

Run the Release editor from a writable directory with the default scene and leave the window visible. Each launch replaces arcglass-frames.csv in the working directory. Copy the file before starting another run.

~~~powershell
.\EngineEditor.exe --capture-frames
python path\to\scripts\frame_pacing.py arcglass-frames.csv
~~~

The editor discards 60 loop intervals and writes the next 300 to CSV after sampling. Each sample measures wall time between successive loop starts before the simulation clamps long intervals. It includes event handling, graphics work, Present with vertical synchronization and the explicit GPU wait. The median uses the middle pair. The 95th percentile is the 285th smallest of 300 samples.

## Capture conditions

Windows, Intel Core i3 13100F, NVIDIA GeForce GTX 1660 SUPER, driver 32.0.16.1714. Default 1440 × 900 client, eight entities, static camera. Another editor instance was open during development. Desktop activity was uncontrolled. The shader model is 5.1.

## Interpretation

These measurements describe application pacing on one desktop. VSync limits throughput. A PIX capture with timestamp queries would be needed to isolate the viewport cost. There is no paired baseline for the previous scene.

## Release captures

FXC /O3 pixel shader. [Raw CSV files](measurements/).

| Capture | Median ms | p95 ms | Maximum ms | Over 20 ms |
| --- | ---: | ---: | ---: | ---: |
| 1 | 16.661 | 18.176 | 65.064 | 2 |
| 2 | 16.664 | 17.709 | 19.602 | 0 |
| 3 | 16.659 | 17.814 | 20.390 | 1 |

Three of 900 samples exceeded 20 ms. The longest interval was 65.064 ms in the first run. The CSV alone cannot identify its cause.
