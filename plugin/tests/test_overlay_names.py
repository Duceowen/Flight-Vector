import ast
import builtins
import os
import unittest

PLUGIN = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "Flight Vector")


class OverlayNamesTests(unittest.TestCase):
    """Every name overlay.py uses must be defined or imported there (0.2.0-next.3 called is_below_deadzone without
    importing it, so every tick with a frame failed and nothing was drawn)."""

    def test_no_undefined_global_names(self):
        with open(os.path.join(PLUGIN, "overlay.py"), encoding="utf-8") as f:
            tree = ast.parse(f.read())
        bound = set(dir(builtins)) | {"__file__", "__name__"}
        for node in ast.walk(tree):
            if isinstance(node, (ast.Import, ast.ImportFrom)):
                for a in node.names:
                    bound.add((a.asname or a.name).split(".")[0])
            elif isinstance(node, (ast.FunctionDef, ast.AsyncFunctionDef, ast.ClassDef)):
                bound.add(node.name)
            elif isinstance(node, ast.Name) and isinstance(node.ctx, (ast.Store, ast.Del)):
                bound.add(node.id)
            elif isinstance(node, ast.ExceptHandler) and node.name:
                bound.add(node.name)
            elif isinstance(node, ast.arg):
                bound.add(node.arg)
        # Names bound inside functions count as bound everywhere here: this only catches names that are never bound at all.
        missing = sorted({n.id for n in ast.walk(tree) if isinstance(n, ast.Name) and isinstance(n.ctx, ast.Load)} - bound)
        self.assertEqual(missing, [])


if __name__ == "__main__":
    unittest.main()
