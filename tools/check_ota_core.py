"""The pending-image guard relies on callback order before the first write."""
import hashlib
from pathlib import Path

Import("env")  # noqa: F821
libs = Path(env.PioPlatform().get_package_dir("framework-arduinoespressif32")) / "libraries"
for source, expected in {
    "ArduinoOTA/src/ArduinoOTA.cpp": "6455975ebfadccbe2acb4dd3a02d714a84b0fece7b32356d63038fc8d5dd9360",
    "Update/src/Updater.cpp": "dabc906469d6c4d4e31bc3cc35aa9a1452122c53c2ce6a790f9583f215e968b5",
}.items():
    if hashlib.sha256((libs / source).read_bytes()).hexdigest() != expected:
        raise RuntimeError(f"Revisar autenticación y orden de escritura tras cambio de {source}")
