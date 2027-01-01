#include "../src/display_query.h"
#include <cassert>

int main() {
    using namespace display::query;
    // Nested workspace IDs, a title containing JSON-like text, another
    // game's focused window and a hidden window all need to be ignored.
    constexpr Text clients = R"([
        {"address":"0x01","mapped":true,"title":"Game","size":[3840,2160],"monitor":1,"pid":200},
        {"address":"0x02","mapped":false,"size":[3840,2160],"monitor":1,"pid":100},
        {"address":"0x03","mapped":true,"size":[640,480],"monitor":1,"pid":100,"focusHistoryID":0},
        {"title":"{ \"monitor\": 1 }","workspace":{"id":77,"monitor":1},
         "at":[-3840,0], "address":"0x04","mapped":true,"monitor":2,"pid":100,
         "size":[3840, 2160], "focusHistoryID":3},
        {"address":"0x05","mapped":true,"size":[3840,2160],"monitor":3,"pid":100,"focusHistoryID":4}
    ])";
    constexpr Text monitors = R"([
        {"id":1,"stereo":"mono","focused":true},
        {"activeWorkspace":{"id":1,"stereo":"mono"},"id":2,"stereo":"sbs","scale":1.5,"transform":0},
        {"id":3,"stereo":"sr"},
        {"id":4,"stereo":"sbs","transform":1},
        {"id":5,"name":"DP-1"}
    ])";
    assert(monitor(clients,100,3840,2160)==2);
    assert(monitor(clients,100,640,480)==1);
    assert(monitor(clients,200,3840,2160)==1);
    assert(monitor(clients,300,3840,2160)==-1);
    assert(monitor(clients,0,3840,2160)==-1);
    assert(output(monitors,1)==0);
    assert(output(monitors,2)==1);
    assert(output(monitors,3)==0);
    assert(output(monitors,4)==0);
    assert(output(monitors,5)==0);
    assert(output(monitors,77)==-1);
    assert(output("",2)==-1);
    assert(output("[]",2)==-1);
    assert(output(monitors.substr(0,monitors.size()-1),2)==-1);
    assert(monitor(clients.substr(0,clients.size()-1),100,3840,2160)==-1);
    assert(output(R"([{"id":2,"stereo":"sbs"}]garbage)",2)==-1);
}
