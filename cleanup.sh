#!/bin/ksh
# Convert AppleSingle -> AppleDouble, then strip empty resource forks.
# Run from the directory containing the driver source files.

echo "Converting to AppleDouble..."
find . -type f -exec fcnvt -d {} \;

echo "Removing resource-fork files..."
# AppleDouble on A/UX often creates ._filename or filename/rsrc
find . -name '._*' -type f -exec rm -f {} \;
find . -name rsrc -type f -o -name rsrc -type d | xargs rm -rf 2>/dev/null

echo "Removing empty directories left behind..."
find . -type d -empty -delete 2>/dev/null

echo "Done."
ls -laR
