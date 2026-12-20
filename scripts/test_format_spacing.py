"""Regression tests for blank-line rules shared by manual formatting and pre-commit."""

from pathlib import Path
import unittest

from format import load_spacing

spaced = load_spacing()


class SpacingTests(unittest.TestCase):
    def check_spacing(self, name, expected):
        path = Path(name)
        formatted = expected.encode()
        self.assertEqual(spaced(path, formatted.replace(b"\n\n", b"\n")), formatted)
        self.assertEqual(spaced(path, formatted), formatted)

    def test_vue_script_only(self):
        self.check_spacing(
            "Example.vue",
            """<script setup lang="ts">
import { ref } from 'vue'

const value = ref(1)

/** Read the value. */
const read = () => value.value

function reset() {
  value.value = 0
}

reset()
</script>
<template>
  <pre>function a() {}
function b() {}</pre>
</template>
""",
        )

    def test_cpp_comments_and_prototypes(self):
        self.check_spacing(
            "device.h",
            """class Device {
   public:
    /** Open the device. */
    void open();  // May throw.

    /// Close the device.
    void close();
};
""",
        )

    def test_guards_and_blocks(self):
        self.check_spacing(
            "device.cpp",
            """void run() {
    if (!active) return;
    if (!ready) return;

    prepare();

    for (auto& item : items) {
        update(item);
    }

    finish();
}
""",
        )

    def test_no_changes_in_literals_or_disabled_code(self):
        self.check_spacing(
            "test.cpp",
            r"""// clang-format off
void f() {}
void g() {}
// clang-format on
#define TASKS \
    F(first)  \
    F(second)
const char* example = R"cpp(
void a() {}
void b() {}
)cpp";
""",
        )
        self.check_spacing("script.ts", "const code = `function a() {}\nfunction b() {}`\n")


if __name__ == "__main__":
    unittest.main()
