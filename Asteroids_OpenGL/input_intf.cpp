
#include "input_intf.h"
#include "rawinput.h"

int KeyCheck(int keynum)
{
   static int keys[256];
   static int hasrun=0;
   int i;

   if (hasrun==0) //INIT
   {
      for ( i=0; i<256; i++)
         keys[i]=0;
      hasrun=1;
   }
   if (!keys[keynum]&&key[keynum]) //Return True if not in que
   {
      keys[keynum]=1;
      return 1;
   }
   else if (keys[keynum]&&!key[keynum]) //Return False if in que
      keys[keynum]=0;
   return 0;
}

