/* coverreveal_test.c - scrape-then-still-placeholder, flip once, persist. */
#define COVERREVEAL_IMPLEMENTATION
#include "coverreveal.h"

#include <stdio.h>
#include <string.h>

static int fails = 0;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

int main(void)
{
    /* A cover that already existed (no unrevealed record) is shown as itself. */
    CHECK(!CoverReveal_Has(NULL, "Battletoads\tart/battletoads.png"));
    CHECK(!CoverReveal_Has("", "Battletoads\tart/battletoads.png"));
    CHECK(!CoverReveal_Has("Other\tx.png\n", "Battletoads\tart/battletoads.png"));

    {   /* Scrape of a NEW placeholder: stay NEW even though the cover exists. */
        char afterScrape[256];
        const char *key = "Battletoads\tart/battletoads.png";
        CHECK(CoverReveal_Write("", key, 1, afterScrape, sizeof(afterScrape)) == 0);
        CHECK(strcmp(afterScrape, "Battletoads\tart/battletoads.png\n") == 0);
        CHECK(CoverReveal_Has(afterScrape, key));
        /* Restart: the saved list still asks for the placeholder until A. */
        CHECK(CoverReveal_Has("Battletoads\tart/battletoads.png\n", key));
        {   /* Flip finished: revealed once, do not show NEW again. */
            char afterFlip[256];
            CHECK(CoverReveal_Write(afterScrape, key, 0, afterFlip, sizeof(afterFlip)) == 0);
            CHECK(afterFlip[0] == '\0');
            CHECK(!CoverReveal_Has(afterFlip, key));
            CHECK(!CoverReveal_Has("", key));
        }
    }

    {   /* A later scrape of a (again) NEW placeholder can be armed once more. */
        char out[256];
        const char *key = "Game\tc.png";
        CHECK(CoverReveal_Write("", key, 1, out, sizeof(out)) == 0);
        CHECK(CoverReveal_Write(out, key, 0, out, sizeof(out)) == 0);
        CHECK(!CoverReveal_Has(out, key));
        CHECK(CoverReveal_Write(out, key, 1, out, sizeof(out)) == 0);
        CHECK(CoverReveal_Has(out, key));
    }

    {   /* Other unrevealed games are kept; overflow fails cleanly. */
        char out[64];
        CHECK(CoverReveal_Write("Keep\ta.png\n", "New\tb.png", 1, out, sizeof(out)) == 0);
        CHECK(CoverReveal_Has(out, "Keep\ta.png"));
        CHECK(CoverReveal_Has(out, "New\tb.png"));
        CHECK(CoverReveal_Write("Keep\ta.png\n", "New\tb.png", 1, out, 8) == -1);
        CHECK(out[0] == '\0');
    }

    if (fails) {
        fprintf(stderr, "coverreveal_test: %d failed\n", fails);
        return 1;
    }
    printf("coverreveal_test: ok\n");
    return 0;
}
