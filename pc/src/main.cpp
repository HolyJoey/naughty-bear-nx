// naughtybear - ReXGlue Recompiled Project

#include <rex/app/title_app.h>

#include "generated/default/naughtybear_init.h"

class NaughtybearApp : public rex::app::TitleApp {
 public:
  NaughtybearApp() : TitleApp("naughtybear", GetRecompiledModule()) {}
};

REX_TITLE_APP(NaughtybearApp)
