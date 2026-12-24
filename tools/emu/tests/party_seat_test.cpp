// The live pet holds the sixth party seat: nothing can be placed in it, replaced
// in it, or taken out of it by a tap on the party ring.
#include "Arduino.h"
#include "Arduino_GFX_Library.h"
#include "Preferences.h"
#include "pet.h"
#include "party.h"
#include "inventory.h"
#include <cstdio>
#include <cstring>
#include <chrono>
#include <thread>
uint32_t g_seed=1234; FakeSerial Serial; FakeESP ESP; FakeWire Wire;
volatile int g_touchX=0,g_touchY=0; volatile bool g_touchDown=false;
void FakeESP::restart(){exit(0);}
int FakeSerial::available(){return 0;}
String FakeSerial::readStringUntil(char){return String("");}
void setup(); void loop(); void render();
void partyTap(int16_t,int16_t); void boxTap(int16_t,int16_t);
void onTap(int16_t,int16_t);
void drawSaveWarning();
bool startWildBattle(uint8_t, bool);
void battleTap(int16_t,int16_t);
int btlCellIndexAt(int16_t,int16_t);
extern bool battleOpen, btlOver, wildCaught;
extern uint8_t btlMenu, btlBagPage, btlMsgCount;
uint8_t learnableList(uint8_t *, uint8_t);
extern Arduino_Canvas *gfx;
extern bool gNvsLow;
extern uint8_t movePickParty, movePickSlot, movePickPage;
uint8_t uiCurrentScreen();
extern const char *const SCREEN_NAME[];
extern uint64_t confirmUntil;
extern uint8_t dimStage;
extern bool holdFired;
extern Pet pet;
extern bool partyOpen, boxOpen, movePickOpen, releaseConfirm, medalsOpen, evoPickOpen;
extern uint8_t partyDetail, boxSwapFrom;
extern uint16_t boxDetail, boxSel;
extern uint8_t boxPage, boxSort;
extern bool partyPick, handoverStored, boxJumpOpen;
extern uint8_t careMenuKind;
extern uint64_t feedMenuUntil;
extern Inventory bag;
void uiButtonAt(int i, int *cx, int *cy, int *half);

static int bad=0;
static void ck(bool ok,const char*w){printf("%s  %s\n",ok?"PASS":"FAIL",w); if(!ok)bad++;}
void partySlotPos(int i, int *cx, int *cy);
static int SLOT_X(int i){ int x, y; partySlotPos(i, &x, &y); return x; }
static int SLOT_Y(int i){ int x, y; partySlotPos(i, &x, &y); return y; }
bool monSheetBtn(int16_t,int16_t,bool);
static void sheetButtonCenter(bool primary, int &cx, int &cy) {
  int left=466, right=-1, top=466, bottom=-1;
  for (int y=0;y<466;y++) for (int x=0;x<466;x++)
    if (monSheetBtn(x,y,primary)) {
      if (x<left) left=x; if (x>right) right=x;
      if (y<top) top=y; if (y>bottom) bottom=y;
    }
  cx=(left+right)/2; cy=(top+bottom)/2;
}
static PartyMon mon(int16_t dex, uint16_t lvl, const char *nick){
  PartyMon m; m.dex=dex; m.level=lvl; m.ivAtk=m.ivDef=m.ivSpe=m.ivHp=20;
  snprintf(m.nick,sizeof(m.nick),"%s",nick);
  return m;
}
static void clearAll(){
  for(int i=0;i<PARTY_SLOTS;i++) party.releaseAt(i);
  for(auto &m : party.box) m = PartyMon();
  party.boxSave();
  partyOpen=boxOpen=movePickOpen=releaseConfirm=medalsOpen=evoPickOpen=false;
  partyPick=handoverStored=boxJumpOpen=false;
  boxPage=boxSort=0;
  partyDetail=boxDetail=boxSwapFrom=boxSel=0;
}
static void fillBanked(int n){ for(int i=0;i<n;i++) party.slots[i]=mon(10+i,20+i,"MON"); party.save(); }

int main(){
  setup();
  for(int i=0;i<4;i++) render();
  if (pet.awaitingStarter()) pet.chooseStarter(4);
  if (pet.isEgg()) pet.dbgHatchAs(6,false);
  pet.ageMinutes = 60UL*40;
  while (pet.hasLearnOffer()) pet.declineLearn();
  int primaryX, primaryY;
  sheetButtonCenter(true, primaryX, primaryY);
  const int SEAT = PARTY_STORED;

  { clearAll(); fillBanked(3); partyOpen = true;
    render();
    partyTap(SLOT_X(SEAT), SLOT_Y(SEAT));
    ck(!partyDetail && !boxOpen && !boxSwapFrom && party.count()==3 && party.slots[SEAT].empty(),
       "tapping the live pet's seat opens nothing and changes nothing");
    partyTap(SLOT_X(3), SLOT_Y(3));
    ck(boxSwapFrom==4 && party.slots[SEAT].empty(), "an ordinary empty seat still arms a deposit");
    partyTap(SLOT_X(SEAT), SLOT_Y(SEAT));
    ck(party.slots[SEAT].empty() && party.count()==3, "and the live pet's seat still takes nothing");
  }
  { clearAll(); fillBanked(2); party.box[0]=mon(150,50,"BOXED"); party.boxSave();
    partyOpen = true; boxSel = 1;
    partyTap(SLOT_X(SEAT), SLOT_Y(SEAT));
    ck(party.slots[SEAT].empty() && party.box[0].dex==150 && boxSel==1,
       "a boxed creature waiting for a seat cannot be put in the live pet's");
    partyTap(SLOT_X(2), SLOT_Y(2));
    ck(party.slots[2].dex==150 && party.box[0].empty(), "but an ordinary empty seat takes it");
  }
  { clearAll(); fillBanked(PARTY_STORED); party.box[0]=mon(150,50,"BOXED"); party.boxSave();
    partyOpen = true; boxOpen = true; boxDetail = 1;
    boxTap(primaryX, primaryY);          // TO PARTY with the party full
    ck(party.count()==PARTY_STORED && party.slots[SEAT].empty() && party.box[0].dex==150,
       "TO PARTY with five banked does not squeeze a sixth in");
    ck(boxSel==1 && !boxOpen, "it asks which seat to swap instead");
    partyTap(SLOT_X(SEAT), SLOT_Y(SEAT));
    ck(party.slots[SEAT].empty() && party.box[0].dex==150, "and the live pet's seat is not a choice");
    partyTap(SLOT_X(0), SLOT_Y(0));
    ck(party.slots[0].dex==150 && party.box[0].dex==10, "a banked seat is: they swap");
  }
  { clearAll(); fillBanked(PARTY_STORED);
    partyOpen = true; partyPick = true; handoverStored = false;
    const PartyMon before = party.slots[0];
    partyTap(SLOT_X(SEAT), SLOT_Y(SEAT));
    ck(partyPick && party.slots[SEAT].empty() && party.slots[0].dex==before.dex,
       "a newcomer cannot be put in the live pet's seat, nor does the tap decide anything");
  }
  printf("%s\n", bad ? "FAILED" : "ALL PASS");
  return bad ? 1 : 0;
}
