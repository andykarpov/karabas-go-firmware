#include <unity.h>
#include <string.h>
#include "kg_update.h"

void setUp() {}
void tearDown() {}

static void test_core_name() {
  TEST_ASSERT_TRUE(kg_update_core_name_ok("boot.kg"));
  TEST_ASSERT_TRUE(kg_update_core_name_ok("ALF.KG"));
  TEST_ASSERT_TRUE(kg_update_core_name_ok("nanomig_aga.kg"));
  TEST_ASSERT_TRUE(kg_update_core_name_ok("a.kg"));
  TEST_ASSERT_TRUE(kg_update_core_name_ok("my core.kg"));
  TEST_ASSERT_TRUE(kg_update_core_name_ok("abcdefghijklmnopqrstuvwxyz123.kg"));   // 32
  TEST_ASSERT_FALSE(kg_update_core_name_ok("abcdefghijklmnopqrstuvwxyz1234.kg")); // 33
  TEST_ASSERT_FALSE(kg_update_core_name_ok(".kg"));
  TEST_ASSERT_FALSE(kg_update_core_name_ok(""));
  TEST_ASSERT_FALSE(kg_update_core_name_ok("boot.kg3"));
  TEST_ASSERT_FALSE(kg_update_core_name_ok("boot.ini"));
  TEST_ASSERT_FALSE(kg_update_core_name_ok("/boot.kg"));
  TEST_ASSERT_FALSE(kg_update_core_name_ok("../boot.kg"));
  TEST_ASSERT_FALSE(kg_update_core_name_ok("config/boot.kg"));
  TEST_ASSERT_FALSE(kg_update_core_name_ok("c:boot.kg"));
  TEST_ASSERT_FALSE(kg_update_core_name_ok("a\\b.kg"));
  TEST_ASSERT_FALSE(kg_update_core_name_ok("a\"b.kg"));
  TEST_ASSERT_FALSE(kg_update_core_name_ok("a*.kg"));
  TEST_ASSERT_FALSE(kg_update_core_name_ok(".hidden.kg"));
  TEST_ASSERT_FALSE(kg_update_core_name_ok("a .kg"));
  TEST_ASSERT_FALSE(kg_update_core_name_ok("a\tb.kg"));
  TEST_ASSERT_FALSE(kg_update_core_name_ok("\xd0\xb0.kg"));
}

static void test_backup_name() {
  TEST_ASSERT_TRUE(kg_update_backup_name_ok("backup_2026-12-04_16-50-07"));
  TEST_ASSERT_FALSE(kg_update_backup_name_ok("backup_2026-12-04_16-50-0"));
  TEST_ASSERT_FALSE(kg_update_backup_name_ok("backup_2026-12-04_16-50-077"));
  TEST_ASSERT_FALSE(kg_update_backup_name_ok("backup_2026-12-04 16-50-07"));
  TEST_ASSERT_FALSE(kg_update_backup_name_ok("backup_2026-12-04_16:50:07"));
  TEST_ASSERT_FALSE(kg_update_backup_name_ok("Backup_2026-12-04_16-50-07"));
  TEST_ASSERT_FALSE(kg_update_backup_name_ok("backup_../../_16-50-07"));
  TEST_ASSERT_FALSE(kg_update_backup_name_ok(""));
}

static void test_backup_json() {
  char out[512];
  const char *cores[] = { "alf.kg", "boot.kg" };
  int n = kg_update_backup_json(out, sizeof(out), "backup_2026-12-04_16-50-07", "26120223", 3, cores, 2);
  const char *want =
    "{\n"
    "  \"schema\": 1,\n"
    "  \"created\": \"2026-12-04T16:50:07\",\n"
    "  \"firmware\": \"26120223\",\n"
    "  \"firmwareFile\": \"\",\n"
    "  \"board\": 3,\n"
    "  \"modelIndex\": 2,\n"
    "  \"cores\": [\n"
    "    \"alf.kg\",\n"
    "    \"boot.kg\"\n"
    "  ]\n"
    "}\n";
  TEST_ASSERT_EQUAL_STRING(want, out);
  TEST_ASSERT_EQUAL_INT((int) strlen(want), n);

  n = kg_update_backup_json(out, sizeof(out), "backup_2026-12-04_16-50-07", "DEVBUILD", 1, cores, 0);
  TEST_ASSERT_GREATER_THAN(0, n);
  TEST_ASSERT_NOT_NULL(strstr(out, "\"cores\": []\n}\n"));
  TEST_ASSERT_NOT_NULL(strstr(out, "\"modelIndex\": 0,"));
}

static void test_backup_json_refuses() {
  char out[512];
  const char *bad[] = { "a\".kg" };
  const char *ok[] = { "alf.kg" };
  TEST_ASSERT_EQUAL_INT(-1, kg_update_backup_json(out, sizeof(out), "backup_x", "1", 3, ok, 1));
  TEST_ASSERT_EQUAL_INT(-1, kg_update_backup_json(out, sizeof(out), "backup_2026-12-04_16-50-07", "1", 3, bad, 1));
  // too small: every size short of the whole text fails, the whole one fits
  int full = kg_update_backup_json(out, sizeof(out), "backup_2026-12-04_16-50-07", "1", 3, ok, 1);
  TEST_ASSERT_GREATER_THAN(0, full);
  for (int max = 1; max <= full; max++)
    TEST_ASSERT_EQUAL_INT(-1, kg_update_backup_json(out, (size_t) max, "backup_2026-12-04_16-50-07", "1", 3, ok, 1));
  TEST_ASSERT_EQUAL_INT(full, kg_update_backup_json(out, (size_t) full + 1, "backup_2026-12-04_16-50-07", "1", 3, ok, 1));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_core_name);
  RUN_TEST(test_backup_name);
  RUN_TEST(test_backup_json);
  RUN_TEST(test_backup_json_refuses);
  return UNITY_END();
}
