            int i = iv * img_w + iu;
            const uint8_t *src = img;
            unsigned r=255, g=255, b=255, a=255, p=0;
            if (siz==0) p=(src[(i>>1)^3] >> ((i&1)?0:4)) & 15;
            if (siz==1) p=src[i^3];
            if (siz==2) p=((const uint16_t *)img)[i^1];
            if (fmt==2) {
                if (p>255 || !tlut) continue;
                p=((const uint16_t *)tlut)[p^1];
            }
            if (fmt==2 || fmt==0) {
                if (!(p&1))continue;
                r=(p>>11)*255/31;g=(p>>6&31)*255/31;b=(p>>1&31)*255/31;
            } else if (fmt==4) {
                a=(siz==0?p*17:p);
            } else if (fmt==3) {
                if (siz==0) {r=g=b=(p>>1)*255/7;a=(p&1)*255;}
                if (siz==1) {r=g=b=(p>>4)*17;a=(p&15)*17;}
                if (siz==2) {r=g=b=p>>8;a=p&255;}
            }
            if (!a) continue;
            if (tint) {
                r=r*prim[0]/255;g=g*prim[1]/255;b=b*prim[2]/255;a=a*prim[3]/255;
            }
            if (a!=255) {
                uint32_t old=row[x];
                r=(r*a+((old>>16)&255)*(255-a))/255;
                g=(g*a+((old>>8)&255)*(255-a))/255;
                b=(b*a+(old&255)*(255-a))/255;
            }
            row[x]=0xff000000|(r<<16)|(g<<8)|b;
