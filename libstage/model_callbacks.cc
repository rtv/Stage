#include "stage.hh"
using namespace Stg;
using namespace std;

void Model::AddCallback(callback_type_t type, model_callback_t cb, void *user)
{
  // Callbacks run in the order they are added. The same function and
  // argument added twice is registered once (as before, when this was a set).
  std::vector<cb_t> &list = callbacks[type];
  for (const cb_t &c : list)
    if (c.callback == cb && c.arg == user)
      return;
  list.push_back(cb_t(cb, user));

  // debug info - record the global number of registered callbacks
  if (type == CB_UPDATE) {
    assert(world->update_cb_count >= 0);
    world->update_cb_count++;
  }
}

// Remove the callbacks for which doomed() is true; keep update_cb_count in
// step. Returns the number of callbacks left.
template <class Pred> static int RemoveCallbacksIf(Model::callback_type_t type,
                                                   std::vector<Model::cb_t> &list, World *world,
                                                   Pred doomed)
{
  const size_t before = list.size();
  list.erase(std::remove_if(list.begin(), list.end(), doomed), list.end());
  if (type == Model::CB_UPDATE && world) {
    world->update_cb_count -= (int)(before - list.size());
    assert(world->update_cb_count >= 0);
  }
  return list.size();
}

int Model::RemoveCallback(callback_type_t type, model_callback_t callback)
{
  // Remove every registration of this function, whatever its argument. (This
  // used to erase only one added with a NULL argument, while always
  // decrementing update_cb_count.)
  return RemoveCallbacksIf(type, callbacks[type], world,
                           [callback](const cb_t &c) { return c.callback == callback; });
}

int Model::CallCallbacks(callback_type_t type)
{
  // Call a snapshot of the list, so callbacks can add or remove callbacks
  // while we iterate (modifying the set being iterated was undefined). A
  // callback removed by an earlier one in this pass is skipped.
  if (callbacks[type].empty()) // the common case: nothing to copy or call
    return 0;
  const std::vector<cb_t> snapshot(callbacks[type]);
  std::vector<cb_t> doomed;

  for (const cb_t &cba : snapshot) {
    bool still_registered = false;
    for (const cb_t &c : callbacks[type])
      if (c.callback == cba.callback && c.arg == cba.arg) {
        still_registered = true;
        break;
      }
    if (!still_registered)
      continue;

    // callbacks return true if they should be cancelled
    if ((cba.callback)(this, cba.arg))
      doomed.push_back(cba);
  }

  if (doomed.empty())
    return callbacks[type].size();

  return RemoveCallbacksIf(type, callbacks[type], world, [&doomed](const cb_t &c) {
    for (const cb_t &d : doomed)
      if (c.callback == d.callback && c.arg == d.arg)
        return true;
    return false;
  });
}
