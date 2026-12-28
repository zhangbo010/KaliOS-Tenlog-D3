if(tSSID.txt=="")
{
  tMsg.txt="请先输入 WiFi 名称 (SSID)"
}else
{
  prints "TL_WIFI ",0
  prints tSSID.txt,0
  prints "|",0
  prints tPwd.txt,0
  printh 0D
  tMsg.txt="正在发送并重连 WiFi..."
}
