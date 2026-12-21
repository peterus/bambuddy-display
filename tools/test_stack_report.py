"""Tests of stack_report.py on a hand-written call graph."""
import os
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))


def node(title, name, size):
    return f'node: {{ title: "f.c:{title}" label: "{name}\\nf.c:1:1\\n{size} bytes (static)" }}\n'


def edge(src, dst, label=''):
    dst = dst if dst == '__indirect_call' else f'f.c:{dst}'
    return f'edge: {{ sourcename: "f.c:{src}" targetname: "{dst}" label: "{label}" }}\n'


class StackReportTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        src = os.path.join(self.dir.name, 'app.cpp')
        with open(src, 'w') as f:
            f.write('void run() {\n  client.fetch(1);\n}\n')
        graph = (
            node('main', 'int main()', 100)
            + node('run', 'void pocket::run()', 200)
            + node('big', 'virtual void pocket::Client::fetch(int)', 3000)
            + node('small', 'void pocket::small()', 50)
            + node('rec', 'void pocket::rec()', 10)
            + edge('main', 'run')
            + edge('main', 'small')
            + edge('run', '__indirect_call', f'{src}:2:15')
            + edge('small', 'rec')
            + edge('rec', 'rec')
        )
        with open(os.path.join(self.dir.name, 'app.cpp.ci'), 'w') as f:
            f.write('graph: { title: "f.c"\n' + graph + '}\n')

    def tearDown(self):
        self.dir.cleanup()

    def run_report(self, *args):
        return subprocess.run([sys.executable, os.path.join(HERE, 'stack_report.py'),
                               self.dir.name, *args], capture_output=True, text=True)

    def test_virtual_call_resolved_by_method_name(self):
        r = self.run_report()
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn('worst-case stack from main: 3300 bytes', r.stdout)
        self.assertIn('recursion (counted once)', r.stdout)

    def test_budget_and_frame_limit_fail(self):
        r = self.run_report('--budget', '3000', '--max-frame', '2048')
        self.assertEqual(r.returncode, 1)
        self.assertIn('FAIL: worst case 3300 > budget 3000', r.stdout)
        self.assertIn('FAIL: frame 3000 > 2048', r.stdout)

    def test_excluded_function_not_counted(self):
        r = self.run_report('--exclude', 'Client::fetch', '--budget', '400')
        self.assertEqual(r.returncode, 0, r.stdout)
        self.assertIn('worst-case stack from main: 300 bytes', r.stdout)

    def test_excluded_caller_keeps_no_resolved_callees(self):
        # run() reaches fetch() only by its virtual call.
        r = self.run_report('--exclude', r'pocket::run\(')
        self.assertIn('worst-case stack from main: 160 bytes', r.stdout)

    def test_unresolved_calls_limit(self):
        r = self.run_report('--exclude', 'Client::fetch', '--max-unresolved', '0')
        self.assertEqual(r.returncode, 0, r.stdout)
        with open(os.path.join(self.dir.name, 'more.ci'), 'w') as f:
            f.write(edge('small', '__indirect_call', 'nowhere.c:1:1'))
        r = self.run_report('--max-unresolved', '0')
        self.assertEqual(r.returncode, 1)
        self.assertIn('FAIL: 1 unresolved indirect calls > 0', r.stdout)

    def test_c_function_pointer_not_taken_for_a_virtual(self):
        # api->fetch() in C: named like the app's virtual, but a driver API.
        src = os.path.join(self.dir.name, 'drv.c')
        with open(src, 'w') as f:
            f.write('void small(void) {\n  api->fetch(1);\n}\n')
        with open(os.path.join(self.dir.name, 'drv.ci'), 'w') as f:
            f.write(edge('small', '__indirect_call', f'{src}:2:12'))
        r = self.run_report('--exclude', r'pocket::run\(', '--max-unresolved', '0')
        self.assertIn('worst-case stack from main: 160 bytes', r.stdout)
        self.assertIn('FAIL: 1 unresolved indirect calls > 0', r.stdout)

    def test_virtual_call_inside_an_argument(self):
        # GCC labels outer(client.fetch(1)) at the outer '('.
        src = os.path.join(self.dir.name, 'arg.cpp')
        with open(src, 'w') as f:
            f.write('void small() {\n  outer(client.fetch(1));\n}\n')
        with open(os.path.join(self.dir.name, 'arg.ci'), 'w') as f:
            f.write(edge('small', '__indirect_call', f'{src}:2:8'))
        r = self.run_report('--exclude', r'pocket::run\(')
        self.assertIn('worst-case stack from main: 3150 bytes', r.stdout)

    def test_source_root_without_any_call_fails(self):
        r = self.run_report('--source-root', os.path.join(self.dir.name, 'elsewhere'))
        self.assertNotEqual(r.returncode, 0)
        self.assertIn('no indirect call under --source-root', r.stderr)

    def test_unbounded_dynamic_frame_fails(self):
        with open(os.path.join(self.dir.name, 'dyn.ci'), 'w') as f:
            f.write('node: { title: "f.c:small" label: "void pocket::small()\\nf.c:1:1\\n'
                    '50 bytes (dynamic)" }\n')
        r = self.run_report()
        self.assertEqual(r.returncode, 1)
        self.assertIn('FAIL: unbounded dynamic frame on the path', r.stdout)


if __name__ == '__main__':
    unittest.main()
