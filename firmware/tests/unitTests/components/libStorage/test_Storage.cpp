// Copyright (c) 2026 Madusanka Jayarathna. All rights reserved.
// Use of this source code is governed by the MIT license.

#include "unity.h"
#include "libStorage/public/Storage.h"

using FIRMWARE::STORAGE::Storage;

TEST_CASE("Storage: Option defaults match defines.h", "[libStorage]")
{
    Storage::Option opt;
    TEST_ASSERT_EQUAL_UINT32(MAX_FILE_SIZE, opt._maxFileSize);

    opt._maxFileSize = 2048;
    TEST_ASSERT_EQUAL_UINT32(2048, opt._maxFileSize);
}
