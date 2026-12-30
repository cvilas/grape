# Plot

2D time-series plotting

## Design considerations

- Support a range of point and line styles
- Efficient in memory, CPU and GPU usage
- Able to update at display frame rates
- Show/hide legend
- Visually simple layout
  - Dark background
  - Monospace white text annotations and labels
  - Auto initialised visually pleasing trace colors 
- Functional but minimal interactive controls
  - Left drag up/down: pan vertically
  - Scroll wheel: zoom along X axis, with undo support
  - Ctrl + Scroll: zoom in and out Y axis, centered at the cursor
  - Double click: resets view
  - Draggable legend
  - 'f' key toggles FPS diagnostics

![Demo](./docs/demo.png)

## Implementation

- Batches draw calls. One large draw is cheaper than many small ones
- Submits at most the lowest and highest sample per pixel column of each trace. Nothing visible is lost
- Passes data from the writer to the render thread through a lock-free queue
- Keeps the most recent samples of a trace contiguous in memory
- Allocates memory up front. Rendering does not, unless the window grows
- Caches glyphs in textures

### Benchmarks

```bash
grape_plot_bench
gbs/tools/compare_bench.sh plot [<commit>]   # compare the working tree with a commit
```

No display is needed.

### Plot Window Layout

Constant          | Role
------------------|------
`BORDER_SZ`       | Outer padding on every edge 
`MARGIN_SZ`       | Gap between adjacent elements 
`TITLE_FONT_PT`   | Title text height 
`DEFAULT_FONT_PT` | Axis-label and legend text height |
`TICK_FONT_PT`    | Tick-label text height |
`TICK_LEN`        | Tick mark length (both axes) |
`TICK_LABEL_LEN`  | Max significant digits in a tick label |

![Layout](./docs/window_layout.drawio.svg)

