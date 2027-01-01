#include <assert.h>
#include <limits.h>
#include "../firmware/core/nam_balance_policy.h"
int main(void)
{
    for(unsigned a=0;a<4000;a+=17)
        for(unsigned b=0;b<4000;b+=19)
            for(unsigned s=1;s<=22;s++) {
                unsigned expected=s;
                if(a>b+b/8 && s>1) --expected;
                else if(b>a+a/8 && s<22) ++expected;
                assert(nam_balance_split(s,1,a,b,4000,0,0)==expected);
                assert(nam_balance_split(s,1,a,b,0,1,0)==expected);
                unsigned x=nam_balance_split(s,1,a,b,4000,1,0);
                assert(x>=1 && x<=22 && x+1>=s && x<=s+1);
                if(b>=3000) assert(x>=s);
                x=nam_balance_split(s,1,a,b,4000,1,1);
                assert(x<=s);
            }
    assert(nam_balance_split(12,1,1800,1800,4000,1,0)==11);
    assert(nam_balance_split(12,1,1800,1800,4000,0,0)==12);
    assert(nam_balance_split(14,14,3000,1000,0,1,0)==14);
    assert(nam_balance_split(12,1,1000,3200,4000,1,0)==13);
    return 0;
}
