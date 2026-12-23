#include "sealed.h"
#include "storage/device_password.h"

#include <cstdio>

using namespace aloop;

namespace {

int failures = 0;

void check(const char* name, bool good) {
    printf("%s%s\n", good ? "ok   " : "FAIL ", name);
    if (!good) failures++;
}

struct Known { std::string password, hash; };

const Known kMadeByOpenssl[] = {
    { "mc420", "$6$rounds=5000$aloopsalt$WLEurvJ27qLSJJCm.l88H9kHaW2lPyZIcfSZi.4nUKAFIk4Zmklxm5CUozj1rru4Qx1IaUCCyrzWdswB48JLA." },
    { "Hello world!", "$6$rounds=5000$saltstring$svn8UoSVapNtMuq1ukKS4tPQd8iKwSMHWjl/O817G3uBnIFNjnQJuesI68u4OTLiBFdcbYEdFCoEOfaS35inz1" },
    { "a", "$6$rounds=1000$x$Aa7nCEkUJ0sIbDJiTPKvxJucQTKoFOp1EAKMSWqkzdiaRLP2DgJDYs6pDWajTrxeG/i83EPwY2MMnDNRxyT.1." },
    { "correct horse battery staple, and a good deal more than sixty-four bytes of it", "$6$rounds=1400$0123456789abcdef$Kk3tfo.d4sKgfExqqtTMnGdo3YeA89IkWGcfQjDc0IWZwZGzICD05vy/0HAGMP/HzSG6jOe9dFl9qPmTEk9dT." },
    { "pässwörd-ünd-mehr", "$6$rounds=10000$roundedup$SpSf5l2RL/JN1jrA1P9M8wuxMCTt4LLKBXgh.qQvXeJ2AGx6ftWls3a2CZJbeHgvv6T9Q2EXfcIqiSjKkqp6J/" },
    { std::string(128, 'x'), "$6$rounds=1000$./AZaz09$IZ3GQplx1WdUrqPE5Xc7g.KEyQs3FRhlgI.GmadN1iLKpltWBcI5BLPCzcNrHu/J1eVzeRtP1W3nd547Z5.iu." },
};

}

int main() {
    bool open = true, shut = true;
    for (const Known& k : kMadeByOpenssl) {
        open = open && opensRootHash(k.password, k.hash);
        shut = shut && !opensRootHash(k.password + " ", k.hash) && !opensRootHash("", k.hash);
    }
    check("the hash is the one OpenSSL and the system's login make", open);
    check("and opens to nothing else", shut);
    std::string plain = kMadeByOpenssl[0].hash;
    plain.erase(3, std::string("rounds=5000$").size());
    check("a hash that names no rounds has 5000", opensRootHash("mc420", plain));
    check("the published hash is the default password's", opensRootHash(kDefaultDevicePassword, kPublishedRootHash));
    const std::string mine = rootHashOf("our own words", "0123456789abcdef");
    check("a hash made here is slow and opens with its password", mine.compare(0, 18, "$6$rounds=200000$0") == 0 && isRootHash(mine) && opensRootHash("our own words", mine));
    check("half a hash is no hash", !isRootHash(mine.substr(0, mine.size() - 1)) && !isRootHash("") && !isRootHash("*") && !opensRootHash("", ""));
    check("a hash cannot carry a second line into the shadow file", !isRootHash(mine + "\nx::") && !isRootHash("$6$a:b$" + mine.substr(mine.size() - 86)));

    const std::string shadow = "daemon:*:1::::::\nroot:old:19000:0:::::\nsshd:!::0:::::\n";
    const std::string changed = withRootHash(shadow, mine);
    check("only root's hash changes", rootHashIn(shadow) == "old" && rootHashIn(changed) == mine && changed == "daemon:*:1::::::\nroot:" + mine + ":19000:0:::::\nsshd:!::0:::::\n");
    check("a missing root line is added", rootHashIn(withRootHash("sshd:!::0:::::\n", mine)) == mine && rootHashIn(withRootHash("", mine)) == mine);

    check("seven characters are too few, eight are enough, whatever they are", !whyNotAPassword("1234567").empty() && whyNotAPassword("12345678").empty() && !whyNotAPassword("äöüäöüä").empty() && whyNotAPassword("äöüäöüäö").empty());
    check("a line break is refused", !whyNotAPassword("12345678\n9").empty() && !whyNotAPassword(std::string(129, 'x')).empty());

    using portal::Curve25519;
    using portal::hexOf;
    using portal::rawOfHex;
    check("the key exchange gives the answers of RFC 7748 and of OpenSSL",
          hexOf(Curve25519::times(rawOfHex("a546e36bf0527c9d3b16154b82465edd62144c0ac1fc5a18506a2244ba449ac4"), rawOfHex("e6db6867583030db3594c1a424b15f7c726624ec26b3353b10a903a6d0ab1c4c"))) == "c3da55379de9c6908e94ea4df28d084f32eccf03491c71f754b4075577a28552"
              && hexOf(Curve25519::publicOf(rawOfHex("77076d0a7318a57d3c16c17251b26645df4c2f92ebc0992ac177fba51db92c2a"))) == "f8a9535a2d2ff605e8e144d54f4ef5c62313a2055dbb21fddd3fd9c299eb015d");

    printf(failures ? "%d checks failed\n" : "the device password holds\n", failures);
    return failures ? 1 : 0;
}
