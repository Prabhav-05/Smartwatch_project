#include "../smartwatch/transport_protocol.h"
#include "../smartwatch/media_peers.h"
#include "../smartwatch/transport_validation.h"
#include <assert.h>
#include <stdio.h>

int main() {
  assert(transport::canEnrollOwner(true, true, true, false, false, false));
  assert(transport::canEnrollOwner(true, true, false, true, true, false));
  assert(transport::canEnrollOwner(true, true, false, false, false, true));
  assert(!transport::canEnrollOwner(false, true, true, false, false, true));
  assert(!transport::canEnrollOwner(true, false, true, false, false, true));
  assert(!transport::canEnrollOwner(true, true, false, false, true, false));
  assert(!transport::canEnrollOwner(true, true, false, true, false, false));
  uint32_t id = 0; std::string payload;
  assert(transport::sequence("SEQ|4294967295|CALL|0", id, payload));
  assert(id == UINT32_MAX && payload == "CALL|0");
  for (auto wire : {"SEQ|-1|CALL|0", "SEQ|4294967296|CALL|0", "SEQ||CALL|0", "SEQ|1|", "SEQ|1|SEQ|2|CALL|0", "SEQ|1x|CALL|0"})
    assert(!transport::sequence(wire, id, payload));
  transport::Receipts receipts;
  assert(receipts.lookup(5, "STEPS_RESET") == 0);
  receipts.remember(5, "STEPS_RESET");
  assert(receipts.lookup(5, "STEPS_RESET") == 1);
  assert(receipts.lookup(5, "CALL|1|Other|Phone") == -1);
  transport::OtaOwner owner;
  assert(owner.begin(10) && owner.owns(10) && !owner.owns(11));
  assert(!owner.begin(11) && !owner.begin(10));
  owner.clear(); assert(!owner.owns(10) && owner.begin(11));
  transport::ConnectionEpochs epochs;
  const uint32_t old = epochs.begin(10);
  assert(old && epochs.current(10) == old);
  assert(epochs.begin(11) && epochs.begin(12) && epochs.begin(13) == 0);
  epochs.clear(10);
  const uint32_t renewed = epochs.begin(11);
  assert(renewed != old && renewed != 0 && epochs.current(11) == renewed);
  epochs.clear(11); assert(epochs.current(11) == 0);
  assert(transport::receiptPayloadValid("CALL|0"));
  assert(transport::receiptPayloadValid("CALL|1|Me|Phone"));
  assert(!transport::receiptPayloadValid("CALL|oops"));
  assert(!transport::receiptPayloadValid("TIME|not-a-number|0"));
  assert(transport::receiptPayloadValid("TIME|1790000000|19800"));
  assert(transport::receiptPayloadValid("CONFIG|||8000|8000|50|50|0|22:00|07:00|0|1|2"));
  assert(!transport::receiptPayloadValid("CONFIG|||8000|8000|50|oops|0|22:00|07:00|0|1|2"));
  assert(!transport::receiptPayloadValid("CONFIG|||8000|8000|50|50|0|22:00|07:00|0|1|2|EXTRA"));
  assert(transport::receiptPayloadValid("STEPS_RESET"));
  assert(!transport::receiptPayloadValid("STEPS_RESET|ignore-me"));
  assert(!transport::receiptPayloadValid("SIM|raise"));
  assert(!transport::receiptPayloadValid("Unknown|notification"));
  assert(!transport::phoneCommand("Unknown"));
  MediaPeers peers;
  peers.connect(1); auto *phone = peers.find(1); phone->kind = PEER_PHONE; phone->tx = true;
  peers.connect(2); auto *mac = peers.find(2); mac->kind = PEER_MAC; mac->hid = true; mac->tx = true;
  phone->encrypted = phone->bonded = mac->encrypted = mac->bonded = true;
  peers.setMedia(1, "Phone", "Paused", false); peers.setMedia(2, "Mac", "Playing", true);
  assert(peers.commandTarget()->handle == 2);
  mac->encrypted = false;
  assert(!peers.hasMac() && peers.commandTarget()->handle == 1);
  mac->encrypted = true;
  peers.disconnect(2); assert(peers.commandTarget()->handle == 1);
  peers.disconnect(1); peers.connect(1);
  assert(peers.find(1)->receipts.lookup(5, "STEPS_RESET") == 0);
  assert(!peers.find(1)->encrypted && peers.find(1)->kind == PEER_UNKNOWN);
  puts("Transport envelope, replay, owner and peer-generation tests passed.");
}
