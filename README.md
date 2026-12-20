# guikit_plot

Domain-pure scientific plotting and multi-figure workbench library for GuiKit (`guikit::plot`).

## Features

- **Zero-copy scene model** (`FigureSceneView`, `AxesSceneView`, `SeriesSceneView`) backed by `keel::ArrayRef` / `keel::StringRef`.
- **Three-level API**:
  1. Immediate-mode scoped API: `guikit::plot::Plot(ui, "id", opts)` and `guikit::plot::Figure(ui, "id", opts)`.
  2. Retained document & interactive canvas: `FigureDocument` + `FigureCanvas`.
  3. Multi-figure album & explorer: `IFigureHost` (+ built-in `InMemoryFigureHost`), `FiguresGallery`, and `FiguresExplorer`.
- **Chart types**: 2D Cartesian (`Line`, `Stairs`, `Stem`, `Area`, `ErrorBar`, `Scatter`, `Quiver`, `Patch`, `Rectangle`, `ConstantLine`, `Text`, dual `yyaxis`, log scales), Statistical (`Bar`, `Histogram`, `Histogram2`, `BoxChart`), Matrix & Contour (`ImageIndexed`, `ImageRgb`, `Heatmap`, `Contour`, `Contourf`, `Colorbar`), Polar, and 3D (`Surface`, `Mesh`, `Plot3`, `Scatter3`, `Stem3`, `Quiver3`, `Patch`, `Contour3`, `Bar3` with interactive `Az`/`El` orbit).
- **Built-in scientific utilities**: `SceneFinalizer`, named colormaps, `TickEngine`, `AxesLayout`, 1D/2D `Decimator`, `HitTester`, and self-contained `FigureExporter` (`SVG` + `PNG`).
- Zero dependencies on SDL, OpenGL, or IPC (links strictly against `guikit::core` and optionally `keel::imagefile` for PNG export).
