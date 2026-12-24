// Windows host for the translated Xbox 360 game code.

#include <rex/app/title_app.h>

#include "generated/default/apf2k8_init.h"

class Apf2k8App : public rex::app::TitleApp {
 public:
  Apf2k8App() : TitleApp("apf2k8", kPPCImageConfig) {}
};

REX_TITLE_APP(Apf2k8App)
