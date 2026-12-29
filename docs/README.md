# Documentation

## Viewer overview

![Chromaticity viewer — CIE 1931 xy with RGB point cloud](cie-plot-viewer-overview.png)

Screenshot of the external chromaticity viewer while grading in Resolve. The scatter plot is the sampled frame; overlays show the input gamut (orange), optional reference primaries (white), and the Planckian locus (white curve). Switch between **CIE 1931 x,y**, **CIE 1976 u′v′**, and **Kirk (2019) r,g** from the sidebar.

## References

The **Kirk (2019) r,g** diagram implements the chromaticity coordinates from:

> Kirk, R. A. (2019). Chromaticity coordinates for graphic arts based on CIE 2006 LMS with even spacing of Munsell colours. *Color and Imaging Conference*, 27(1), 215–219.  
> https://doi.org/10.2352/issn.2169-2629.2019.27.38

Spectral locus samples use CIE 2006 LMS cone fundamentals (Stockman & Sharpe, 2°); RGB point clouds use the paper’s XYZ→LMS matrix and (r, g) mapping.
