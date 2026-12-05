#pragma once

class Board {
public:
    static Board& GetInstance();
    bool IsNetworkReady();
};
