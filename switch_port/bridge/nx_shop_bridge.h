/* The shop and the evolution choice are the same screen of the game
 * (PORTRAIT_DISPLAY_MODE_SHOP): which of the two it is.
 *
 * evolutionShopActive says it of the table's hole. The slot can also give the
 * evolution, and then GivePrize sets it at every frame; but Sapphire's sign
 * (UpdateSapphireShopSignAnimation, which does not look at the centre hole as
 * Ruby's does) takes it away again once every 43, with the three arrows not
 * lit. The original goes on, as GivePrize asks for the evolution itself; who
 * reads the flag after the frame would see the shop for a moment. The shop is
 * never open with the ball in the centre hole. */
#ifndef NX_SHOP_BRIDGE_H
#define NX_SHOP_BRIDGE_H

static inline bool8 IsEvolutionChoice(const struct PinballGame *g)
{
    return g->evolutionShopActive || g->ballCatchState == TRAP_CENTER_HOLE;
}

/* Something is bought, and nothing more is chosen. (The slot sets the same flag
 * as it stops, and it is still set as its evolution is chosen: that choice does
 * not look at it, and ends with catchModeEventTimer.) */
static inline bool8 IsShopDone(const struct PinballGame *g)
{
    return (g->prizeSelected && !IsEvolutionChoice(g)) || g->catchModeEventTimer != 0;
}

#endif
