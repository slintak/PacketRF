import asyncio
import time
import unittest

from mgmt.cli.main import MgmtShellCompleter


class GoodCache:
    def __init__(self) -> None:
        self.roots = ["system", "interface", "crypto", "ip"]
        self.commands = [
            "/system/status",
            "/system/tasks",
            "/interface/list",
            "/interface/np2/status",
            "/interface/np2/set",
            "/interface/us0/status",
            "/ip/pool/list",
            "/ip/pool/pool1/info",
            "/ip/pool/pool1/set",
            "/crypto/device",
            "/crypto/keys/list",
        ]

    def get_roots(self) -> list[str]:
        return list(self.roots)

    def get_command_paths(self) -> list[str]:
        return list(self.commands)

    def get_set_keys_for_path(self, path: str, *, allow_network: bool = True) -> list[str]:
        _ = allow_network
        if path == "/interface/np2/set":
            return ["enabled", "mtu"]
        if path == "/ip/pool/pool1/set":
            return ["enabled", "max_allocations"]
        return []


class BadCache:
    def __init__(self) -> None:
        self.roots = None
        self.commands = None

    def get_roots(self) -> list[str]:
        raise RuntimeError("boom")

    def get_command_paths(self) -> list[str]:
        raise RuntimeError("boom")

    def get_set_keys_for_path(self, path: str, *, allow_network: bool = True) -> list[str]:
        _ = path, allow_network
        raise RuntimeError("boom")


class ColdCache:
    def __init__(self) -> None:
        self.roots = None
        self.commands = None

    def get_roots(self) -> list[str]:
        self.roots = ["system", "interface", "crypto", "ip"]
        return list(self.roots)

    def get_command_paths(self) -> list[str]:
        self.commands = [
            "/interface/list",
            "/interface/np2/status",
            "/interface/np2/set",
            "/interface/us0/status",
            "/system/status",
        ]
        return list(self.commands)

    def get_set_keys_for_path(self, path: str, *, allow_network: bool = True) -> list[str]:
        _ = allow_network
        if path == "/interface/np2/set":
            return ["enabled", "mtu"]
        return []


class FakeDocument:
    def __init__(self, text: str) -> None:
        self.text_before_cursor = text


class ShellCompletionTest(unittest.TestCase):
    def test_root_completion_comes_from_schema_roots(self) -> None:
        completer = MgmtShellCompleter(GoodCache())  # type: ignore[arg-type]
        items = [item.text for item in completer.get_completions(FakeDocument(""), None)]
        self.assertIn("/system/", items)
        self.assertIn("/interface/", items)
        self.assertIn("help", items)

    def test_path_completion_uses_command_tree(self) -> None:
        completer = MgmtShellCompleter(GoodCache())  # type: ignore[arg-type]
        items = [item.text for item in completer.get_completions(FakeDocument("/interface/"), None)]
        self.assertIn("/interface/list", items)
        self.assertIn("/interface/np2/", items)

    def test_set_completion_uses_schema_keys(self) -> None:
        completer = MgmtShellCompleter(GoodCache())  # type: ignore[arg-type]
        items = [item.text for item in completer.get_completions(FakeDocument("/interface/np2/set "), None)]
        self.assertIn("enabled=", items)
        self.assertIn("mtu=", items)

    def test_async_completion_fetches_from_cold_cache(self) -> None:
        completer = MgmtShellCompleter(ColdCache())  # type: ignore[arg-type]

        async def collect() -> list[str]:
            out: list[str] = []
            async for item in completer.get_completions_async(FakeDocument("/interface/"), None):
                out.append(item.text)
            return out

        _ = asyncio.run(collect())

        for _ in range(20):
            if completer._cache.commands is not None:
                break
            time.sleep(0.01)

        items = [item.text for item in completer.get_completions(FakeDocument("/interface/"), None)]
        self.assertIn("/interface/np2/", items)

    def test_completion_failures_are_suppressed(self) -> None:
        completer = MgmtShellCompleter(BadCache())  # type: ignore[arg-type]
        items = list(completer.get_completions(FakeDocument("/interface/"), None))
        self.assertTrue(all(item.text.startswith("/") for item in items))

    def test_network_schema_disabled_mode_never_fetches(self) -> None:
        cache = ColdCache()
        completer = MgmtShellCompleter(cache, allow_network_schema=False)  # type: ignore[arg-type]
        _ = list(completer.get_completions(FakeDocument("/interface/"), None))
        self.assertIsNone(cache.commands)


if __name__ == "__main__":
    unittest.main()
