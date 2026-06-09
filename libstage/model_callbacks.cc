#include "stage.hh"
using namespace Stg;
using namespace std;

void Model::AddCallback(callback_type_t type, model_callback_t cb, void *user)
{
  // callbacks[address].insert( cb_t( cb, user ));
  callbacks[type].insert(cb_t(cb, user));

  // debug info - record the global number of registered callbacks
  if (type == CB_UPDATE) {
    assert(world->update_cb_count >= 0);
    world->update_cb_count++;
  }
}

int Model::RemoveCallback(callback_type_t type, model_callback_t callback)
{
  set<cb_t> &callset = callbacks[type];
  callset.erase(cb_t(callback, NULL));

  if (type == CB_UPDATE) {
    world->update_cb_count--;
    assert(world->update_cb_count >= 0);
  }

  // return the number of callbacks remaining for this address. Useful
  // for detecting when there are none.
  return callset.size();
}

int Model::CallCallbacks(callback_type_t type)
{
  // maintain a list of callbacks that should be cancelled
  vector<cb_t> doomed;

  set<cb_t> &callset = callbacks[type];

  for (const cb_t &cba : callset) {
    // callbacks return true if they should be cancelled
    if ((cba.callback)(this, cba.arg))
      doomed.push_back(cba);
  }

  for (const cb_t &cba : doomed)
    callset.erase(cba);

  // return the number of callbacks remaining for this address. Useful
  // for detecting when there are none.
  return callset.size();
}
