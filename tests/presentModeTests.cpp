#include "doctest/doctest.h"

#include "rhi/device.h"

using rasm::PresentMode;
using rasm::rhi::choosePresentMode;

TEST_CASE("choosePresentMode: the mode asked for, or the nearest one the window has")
{
    // FIFO is everywhere, so nothing replaces it.
    CHECK(choosePresentMode(PresentMode::FIFO, false, false) == PresentMode::FIFO);
    CHECK(choosePresentMode(PresentMode::FIFO, true, true) == PresentMode::FIFO);

    CHECK(choosePresentMode(PresentMode::MAILBOX, true, false) == PresentMode::MAILBOX);
    // Never IMMEDIATE for MAILBOX: it would tear where the application asked for no tearing.
    CHECK(choosePresentMode(PresentMode::MAILBOX, false, true) == PresentMode::FIFO);

    CHECK(choosePresentMode(PresentMode::IMMEDIATE, false, true) == PresentMode::IMMEDIATE);
    CHECK(choosePresentMode(PresentMode::IMMEDIATE, true, false) == PresentMode::MAILBOX);
    CHECK(choosePresentMode(PresentMode::IMMEDIATE, false, false) == PresentMode::FIFO);
}
