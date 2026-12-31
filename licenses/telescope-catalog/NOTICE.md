# GoTo catalog data

`telescope-catalog.tsv` adapts [OpenNGC by Mattia Verga and contributors](https://github.com/mattiaverga/OpenNGC/tree/d839b002484f4de9b3c3ead060df2bf12bc1e072) and [HYG v4.1 by David Nash / Astronexus](https://github.com/astronexus/HYG-Database/tree/3bf37f4b2d5460e1278286320d1d62fab9b493c1). The adapted data is distributed under [CC BY-SA 4.0](https://creativecommons.org/licenses/by-sa/4.0/).

The conversion retains all rows from OpenNGC NGC.csv and addendum.csv and all stellar rows from HYG v4.1. It selects identifiers, aliases, names, classification and coordinates, normalizes display identifiers and converts equatorial positions to decimal degrees. HYG's solar placeholder is omitted. Records without coordinates remain visible as references. The AstroPhoto application source has its own license.

OpenNGC incorporates object data from NASA/IPAC NED, SIMBAD, HyperLEDA and HEASARC. Review the upstream acknowledgments and per-field provenance in the original tables. HYG combines Hipparcos, Yale Bright Star and Gliese data with additional stellar identifications.
