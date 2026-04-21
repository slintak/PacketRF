"""PacketRF firmware management CLI package."""

__version__ = "0.1.0"

from .discovery import SchemaDiscovery
from .ip4 import coerce_ipv4_u32, format_ipv4_u32, parse_ipv4_text
from .mgmt_client import MgmtClient, normalize_command_response

__all__ = [
    "__version__",
    "MgmtClient",
    "SchemaDiscovery",
    "normalize_command_response",
    "coerce_ipv4_u32",
    "format_ipv4_u32",
    "parse_ipv4_text",
]
