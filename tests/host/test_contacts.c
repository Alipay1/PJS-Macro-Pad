#include "services/mp_contacts.h"
#include "../../components/macropad_board/mp_touch_validate.h"
#include "../../components/macropad_board/mp_st7123_report.h"
#include <assert.h>
#include <stdio.h>
int main(void)
{
    uint8_t limits[]={1,224,3,86,5}, reports[35]={0};
    assert(mp_st_descriptor(limits,480,854)); limits[4]=255; assert(!mp_st_descriptor(limits,480,854));
    limits[4]=0; assert(!mp_st_descriptor(limits,480,854));
    bool down=false; uint16_t x,y;
    assert(mp_st_first_contact(reports,35,480,854,&down,&x,&y)==ESP_OK && !down);
    reports[7]=0x81;reports[8]=0xdf;reports[9]=3;reports[10]=0x55;
    assert(mp_st_first_contact(reports,35,480,854,&down,&x,&y)==ESP_OK && down && x==479 && y==853);
    reports[14]=0xaa;assert(mp_st_first_contact(reports,35,480,854,&down,&x,&y)==ESP_ERR_INVALID_RESPONSE && !down);
    assert(mp_st_first_contact(reports,3,480,854,&down,&x,&y)==ESP_ERR_INVALID_SIZE);
    bool lift=false;
    assert(mp_touch_validate(ESP_OK,true,479,853,480,854,&lift)==ESP_OK);
    assert(mp_touch_validate(ESP_OK,true,10752,0,480,854,&lift)==ESP_ERR_INVALID_RESPONSE && lift);
    assert(mp_touch_validate(ESP_OK,true,1,1,480,854,&lift)!=ESP_OK && lift);
    assert(mp_touch_validate(ESP_OK,false,0,0,480,854,&lift)==ESP_OK && !lift);
    assert(mp_touch_validate(ESP_FAIL,false,0,0,480,854,&lift)==ESP_FAIL && lift);
    assert(mp_touch_validate(ESP_OK,false,0,0,480,854,&lift)==ESP_OK && !lift);
    assert(mp_touch_validate(ESP_OK,true,0,854,480,854,&lift)!=ESP_OK);
    mp_contacts_t q = {0};
    mp_contacts_push(&q,(mp_contact_t){.x=1,.down=true});
    mp_contacts_push(&q,(mp_contact_t){.x=2,.down=true});
    mp_contacts_push(&q,(mp_contact_t){0});
    mp_contacts_push(&q,(mp_contact_t){.x=3,.down=true});
    assert(q.count==3 && mp_contacts_next(&q).x==2 && !mp_contacts_next(&q).down);
    assert(mp_contacts_next(&q).x==3 && mp_contacts_next(&q).down);
    for(int i=0;i<9;++i) mp_contacts_push(&q,(mp_contact_t){.down=!(i%2)});
    assert(q.wait_lift && mp_contacts_next(&q).failed);
    mp_contacts_push(&q,(mp_contact_t){.down=true}); assert(mp_contacts_next(&q).failed);
    mp_contacts_push(&q,(mp_contact_t){0}); assert(!q.wait_lift && !mp_contacts_next(&q).failed);
    puts("touch edges, move coalescing, overflow cancel and release OK");
}
