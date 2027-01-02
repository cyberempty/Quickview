#!/bin/sh
# Double-click on a Mac to build Quickview.app (see README.md for the tools needed)
cd "$(dirname "$0")/../Quickview-Source-code" && sh build-macos.sh && open build-macos
