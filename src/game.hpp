#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace kpw {
enum class Kind { Attack1, Attack2, Attack3, Dual1, Dual2, Dual3, Defense1, Defense2, Defense3,
    Double, Half, Steal, Bomb8848, DrawMore, Copy, Eggplant, Delay, Revenge, Mine, Pearl, Pill,
    Skill1, Skill2, Skill3 };
enum class Hero { Warrior, Priest, Wizard, Scientist };
enum class Phase { Lobby, Draw, PearlPick, Play, OfferCombo, MagicManage, ChooseGuess, Guess, Cleanup, DuelVote, DuelRps, DuelSetup, Done };
enum class Damage { Attack, Mechanic, Code };
struct Card { Kind original=Kind::Attack1, kind=Kind::Attack1; bool revealed=false; int freshRound=0; bool discardDrawChain=false; };
struct HeroSlot { Hero hero=Hero::Warrior; bool alive=true; int egg=0; }; // Slot number is vector offset + 1. egg=0 means original.
struct CardInfo { const char* name; int copies, level; };
struct Result { bool ok; std::string message; };
struct Strike { int to, amount; Damage type; std::string source{}; }; // Damage expected before shields.
struct ReplayDelta { std::array<int,2> hp{0,0}; std::array<int,2> shields{0,0}; std::array<int,2> attack{0,0}; std::array<int,2> restoredAttack{0,0}; };
struct FinalCard { Kind kind; bool upgraded=false, doubled=false; };
struct FinalRecord { int player=-1; std::vector<FinalCard> cards; ReplayDelta original; bool redirected=false; };
struct PendingFinal { int player=-1; std::vector<FinalCard> oldCards,newCards; std::vector<Kind> guessChoices; bool delayNew=false; int guessIndex=-1; };

struct Player {
    std::string name;
    int hp=120, shield=0, warriorUntil=0, handLimit=5, lastStolenTurn=-999, lastPearlTurn=-999;
    bool sacrificed=false, drawDone=false, cleanupDone=false, optionalDiscard=false;
    bool guessReady=false, blockSkill=false, wizardReady=false; // wizard effect owned by its caster
    int wizardDamage=0, wizardCastTurn=-1, cherry=0;
    int pending8848=0, pendingRevenge=0;
    bool effectUsed=false, playedThisTurn=false;
    std::array<std::array<bool,3>,4> skillFired{};
    std::array<bool,24> playedKind{};
    std::vector<int> hand, protection, pearlUntil;
    std::vector<HeroSlot> heroes;
    std::vector<FinalCard> delayed;
    // Ledger for retaliation/defense: damage allowed to be mitigated for previous player's attack.
    // These are updated by combat routines, not by arbitrary HP changes.
    int incomingAttack=0, incomingMechanic=0, incomingAttackHealed=0;
};

const CardInfo& info(Kind);
const char* heroName(Hero);
bool isAttack(Kind), isDefense(Kind), isSkill(Kind), freeDiscard(Kind);
int rank(Kind);
int readInt(std::string_view, int minimum=0, int maximum=1000000); // throws std::runtime_error with friendly error
Hero readHero(std::string_view); // warrior/priest/wizard/scientist or Chinese
bool requireArgCount(const std::vector<std::string>&, std::size_t lo, std::size_t hi); // throws on mismatch

class Game {
public:
    explicit Game(std::uint32_t seed=1);
    Result act(int player, std::string_view line); // copy-then-commit; errors change nothing
    std::string view(int player) const;
    std::string battleLog(const std::string& command) const;
    int focused() const; // 0/1 whose input is expected, -1 if done
    bool finished() const { return phase==Phase::Done; }
    Phase phase=Phase::Lobby;
    int turn=0, round=0, actor=0, first=0, nextFirst=0, maxHP=120, initialHP=120;
    int magicActor=-1, magicTarget=-1, magicRound=-1; // magicRound is the resulting round
    bool magicCleanup=false, duelSetup=false;
    bool magicPickOpen=false;
    int pearlPickCard=0;
    int comboActor=-1, comboFirst=0, comboOther=0; // original offered card id, other id
    int winner=-2; // -2 ongoing, -1 draw, 0/1 winner
    std::array<Player,2> p;
    std::array<int,2> votes{-1,-1}, rps{-1,-1}, rpsWins{0,0};
    std::array<bool,2> wantsSacrifice{false,false}; // optional tiebreak use
    std::array<int,2> sacrificeSlot{0,0};
    int rpsReason=0;
    std::mt19937 rng;
    std::vector<Card> cards; // cards[0] sentinel, ID equals offset
    std::vector<int> deck, discard; // top deck is .back()
    std::vector<std::string> events; // full public-only log of the current match
    PendingFinal pending;
    // Filled only on an action-preview copy; never part of a live match.
    bool previewing=false;
    std::array<std::vector<std::string>,2> previewEvents;
    void notePreview(int,std::string);
    // Previous actual final is stored per actor and valid only when it's the immediately preceding turn, including across rounds.
    std::array<FinalRecord,2> lastFinal;
    std::array<int,2> lastFinalTurn{-1,-1};

    // Board support, defined in game.cpp.
    void execute(int, const std::vector<std::string>&);
    void say(std::string);
    bool owns(int,int) const;
    bool inHand(int,int) const;
    void removeOwned(int,int); // throws before mutating if not owned
    void throwAway(int);       // actual id already removed from zone by caller; reset copy/revealed
    void useUp(int,int);       // removeOwned + throwAway
    int protectLimit(int) const;
    int nextProtectLimit(int) const;
    int availableHero(int,std::string_view) const; // 1-based numeric slot or hero name; throws if missing/ambiguous
    void beginRound();
    void beginTurn(int);
    void endTurn(int);        // handles wizard watch ending, moves to other or cleanup if empty
    void afterAction(int);    // enforce empty hand; flush pending non-final effects at an empty-hand boundary
    void beginCleanup(int next,bool magic=false);
    void completeCleanup();
    void checkGameOver(bool deckExhausted);
    void move(int,int,bool protect); // caller decides phase permission
    void exchange(int,const std::vector<int>& toProtection,const std::vector<int>& toHand);
    void drawCard(int,int);     // given owned-free id, grants/handles mine and marks fresh
    void drawMore(int,int);      // use steal-a-draw card
    bool canFinal(int) const;
    bool hasLegal(int) const;
    void chooseHeroes(int,Hero,Hero);
    void checkInvariants() const;

    // Combat, defined in combat.cpp.
    void heal(int,int,std::string_view,std::string_view previewSource={});
    void setHP(int,int,std::string_view);
    void hurt(int,int,Damage,std::string_view); // one independent incoming injury
    void hurtGroup(const std::vector<Strike>&,std::string_view); // one shield per target, non-code portions combined
    void resolveAuxDamage(int); // pending Revenge and/or active 8848, end of non-final (ordinary magic/empty hand)
    void finishWizard(int playerWhoJustPlayed);
    void useHalf(int);
    void usePriestGuard(int);
    int revengeAmount(int) const;
    void submitFinal(int,const std::vector<std::string>&); // args <id> <id:heroSlot>...
    void chooseGuess(int,int);
    void answerGuess(int,int);
    void settleFinal();
    void replayFinal(int);
    ReplayDelta applyFinalCards(int,const std::vector<FinalCard>&,int auxAttack=0,int auxMechanic=0);

    // Independent cards and heroes, defined in mechanics.cpp.
    void useMechanic(int,int,const std::vector<std::string>&); // args after card ID
    void offerOrPlayPearlPill(int,int,const std::vector<std::string>&);
    void completeCombo(int,bool);
    void startPill(int,const std::vector<std::string>&);
    void endPill(int);
    void finishPillPick(int,int);
    void useSkill(int,int,int,const std::vector<std::string>&); // card ID, one-based hero slot
    void useSacrifice(int,int); // one-based original hero slot
    bool consumeSkill(int,int,int); // returns effective; consumes card, temp hero, applies repeated/blocked rules; called by combat modifiers too
    int pickHand(int,std::string_view); // target player, 'blind' or number of open card; no leaking secret choice
    void takeCard(int,int,int,bool fromProtection);
};
}
