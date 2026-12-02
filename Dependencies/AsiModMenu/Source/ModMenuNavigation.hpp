#include <algorithm>

namespace asi_menu {
inline constexpr int shownRows = 8;

// A root row opens a page. Closing the panel leaves this cursor intact.
struct Navigation {
    int page = -1;
    int selected = 0;

    void enter(int pageIndex) { page = pageIndex; selected = 0; }
    void back() { selected = page; page = -1; }
    void move(int count, int direction) {
        selected = (selected + count + direction) % count;
    }
    int firstVisible(int count) const {
        return (std::clamp)(selected - shownRows + 1, 0, (std::max)(0, count - shownRows));
    }
};
}
