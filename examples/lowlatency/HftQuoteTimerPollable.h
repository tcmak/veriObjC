#pragma once
#include "HftPollable.h"
#include "HftOrderBook.h"
#include "HftLedger.h"

veriObjC(sealed, final)
@interface HftQuoteTimerPollable : HftPollable {
@private
    HftOrderBook *book;
    HftLedger    *ledger;
}
- (bool)initWithBook:(HftOrderBook *)book_obj ledger:(HftLedger *)ledger_obj veriObjC(cold);
- (HftPollResult)poll:(vticks)now budget:(uint32_t)budget veriObjC(nolatency);
@end
