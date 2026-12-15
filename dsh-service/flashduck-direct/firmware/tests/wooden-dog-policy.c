#include <assert.h>
#include "dog_policy.h"

int main(void)
{
    const uint8_t neutral[] = {0, 0}, up[] = {0x42, 0}, down[] = {0x43, 0};
    const uint8_t left[] = {0x44, 0}, right[] = {0x45, 0}, back[] = {0x24, 0x02};
    const uint8_t legacy[] = {1}, longer[] = {0x42, 0, 0};
    int64_t now = 100;
    dog_policy_t p = {0};
#define REPORT(bytes) dog_report(&p, bytes, sizeof(bytes), now)
    assert(REPORT(up) == DOG_STOP); /* idle at power-on */
    dog_arm(&p, now);
    assert(REPORT(up) == DOG_NO_CHANGE); /* held during arm */
    assert(REPORT(neutral) == DOG_STOP);
    assert(REPORT(left) == DOG_STOP);
    assert(REPORT(right) == DOG_STOP);
    assert(REPORT(up) == DOG_NO_CHANGE); /* no synthetic release */
    assert(REPORT(neutral) == DOG_STOP);
    assert(REPORT(up) == DOG_PULSE);
    assert(REPORT(up) == DOG_NO_CHANGE); /* held, no repeat */
    assert(REPORT(neutral) == DOG_STOP);
    assert(REPORT(up) == DOG_NO_CHANGE); /* start rate cap */
    now += DOG_MIN_START_INTERVAL_US;
    assert(REPORT(up) == DOG_NO_CHANGE); /* cooldown expiry cannot create a new edge */
    assert(REPORT(neutral) == DOG_STOP);
    assert(REPORT(up) == DOG_PULSE);
    assert(REPORT(down) == DOG_STOP && !p.armed_until);
    assert(REPORT(up) == DOG_STOP);
    dog_arm(&p, now);
    assert(REPORT(back) == DOG_STOP && !p.armed_until);
    dog_arm(&p, now);
    assert(REPORT(legacy) == DOG_STOP && !p.armed_until);
    dog_arm(&p, now);
    assert(REPORT(longer) == DOG_STOP && !p.armed_until);
    dog_arm(&p, now);
    assert(dog_disarm(&p) == DOG_STOP); /* disconnect or local stop */
    assert(REPORT(neutral) == DOG_STOP && REPORT(up) == DOG_STOP);
    dog_arm(&p, now);
    now += DOG_ARM_WINDOW_US - DOG_PULSE_US + 1;
    assert(REPORT(neutral) == DOG_STOP && REPORT(up) == DOG_NO_CHANGE);
    now += DOG_PULSE_US - 1;
    assert(REPORT(up) == DOG_STOP && !p.armed_until);

    assert(DOG_ARM_WINDOW_US == 15000000 && DOG_PULSE_US == 1000000);
    dog_arm(&p, now);
    assert(REPORT(neutral) == DOG_STOP && REPORT(up) == DOG_PULSE);
    const int64_t deadline = p.armed_until;
    const int64_t cooldown = p.next_start;
    for (int i = 0; i < 30; ++i) {
        now += 100000; /* well past the hardware cutoff */
        assert(REPORT(up) == DOG_NO_CHANGE);
        assert(p.armed_until == deadline && p.next_start == cooldown);
    }
    assert(REPORT(neutral) == DOG_STOP && REPORT(up) == DOG_PULSE);
    assert(REPORT(left) == DOG_STOP);
    now += DOG_MIN_START_INTERVAL_US;
    assert(REPORT(up) == DOG_NO_CHANGE);
    assert(REPORT(neutral) == DOG_STOP && REPORT(up) == DOG_PULSE);
    const uint8_t other[] = {0x42, 1};
    assert(REPORT(other) == DOG_STOP);
    now += DOG_MIN_START_INTERVAL_US;
    assert(REPORT(up) == DOG_NO_CHANGE);
    assert(REPORT(neutral) == DOG_STOP && REPORT(up) == DOG_PULSE);
    assert(REPORT(back) == DOG_STOP && !p.armed_until);
    dog_arm(&p, now);
    now = p.armed_until - DOG_PULSE_US;
    assert(REPORT(neutral) == DOG_STOP && REPORT(up) == DOG_PULSE);
    assert(dog_disarm(&p) == DOG_STOP); /* link lost during UP */
    now += DOG_PULSE_US;
    assert(REPORT(neutral) == DOG_STOP && REPORT(up) == DOG_STOP);
    dog_arm(&p, now);
    assert(REPORT(up) == DOG_NO_CHANGE);
    assert(REPORT(neutral) == DOG_STOP && REPORT(up) == DOG_PULSE);
    assert(dog_report(&p, NULL, 2, now) == DOG_STOP && !p.armed_until);
}
