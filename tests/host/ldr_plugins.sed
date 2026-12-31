# fm1-base's loader test (base/tests/ldr_test.c) for the plugin build: its app area's end, not 0x93000
/app area == the new/s/0x93000/FL_APP_END/
/off + n > 0x93000u/s/0x93000u/FL_APP_END/
/^int main(/i #include "ldr_xres_check.inc"
/same package again/i { uint32_t n; int ok = xres_ok(logical, &n); if (n) bad += check("its plugins written", ok); }
