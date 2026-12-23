"""The App class for this OS."""
import sys

if sys.platform == "darwin":
    from ._mac_app import MacApp as App
elif sys.platform.startswith("linux"):
    from ._linux_app import LinuxApp as App
else:
    from .app import App

__all__ = ["App"]
