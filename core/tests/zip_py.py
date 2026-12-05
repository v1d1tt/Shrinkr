"""Python's zipfile as the reference for core/tests/zip_diff.cmake.

  zip_py.py extract <archive.zip> <directory>     test every CRC, then extract
  zip_py.py make <deflate|store> <archive.zip> <file>...
"""
import os
import sys
import zipfile

if sys.argv[1] == "extract":
    with zipfile.ZipFile(sys.argv[2]) as z:
        bad = z.testzip()
        if bad is not None:
            sys.exit(f"bad CRC in {bad}")
        z.extractall(sys.argv[3])
else:
    method = zipfile.ZIP_DEFLATED if sys.argv[2] == "deflate" else zipfile.ZIP_STORED
    with zipfile.ZipFile(sys.argv[3], "w", method) as z:
        for path in sys.argv[4:]:
            z.write(path, os.path.basename(path))
