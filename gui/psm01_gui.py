#!/usr/bin/env python3
"""Launcher (also the PyInstaller entry point): python psm01_gui.py"""
import sys

from psm01.gui import main

if __name__ == '__main__':
    sys.exit(main())
