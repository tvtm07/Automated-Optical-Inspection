import os
import pandas as pd
import torch
import torch.nn as nn
import torch.optim as optim
from torch.utils.data import Dataset, DataLoader
from torchvision import transforms
from PIL import Image
import timm
from sklearn.model_selection import train_test_split
from sklearn.metrics import balanced_accuracy_score
import numpy as np

# --- 1. CẤU HÌNH THÔNG SỐ (Dựa theo báo cáo Model 2) ---
CSV_FILE = 'tong_hop_nhan.csv'
IMG_DIR = '.'             # Thư mục gốc chứa ảnh (có thể cần đổi nếu đường dẫn trong csv khác)
IMG_SIZE = 128            # Đầu vào 128x128
BATCH_SIZE = 32
EPOCHS = 30
LR = 1e-3
FREEZE_EPOCHS = 4         # Đóng băng backbone 4 epoch đầu
LABEL_SMOOTHING = 0.05    # Label smoothing 0.05

device = torch.device("cuda" if torch.cuda.is_available() else "cpu")
print(f"Đang train trên: {device}")

# --- 2. XỬ LÝ DỮ LIỆU ---
class PadDataset(Dataset):
    def __init__(self, dataframe, img_dir, transform=None):
        self.df = dataframe.reset_index(drop=True)
        self.img_dir = img_dir
        self.transform = transform
        # Map nhãn: good -> 0, ng -> 1
        self.label_map = {"good": 0, "ng": 1}

    def __len__(self):
        return len(self.df)

    def __getitem__(self, idx):
        img_path = os.path.join(self.img_dir, self.df.loc[idx, 'path'])
        # Mở ảnh bằng PIL và chuyển sang RGB
        image = Image.open(img_path).convert("RGB")
        
        label_str = self.df.loc[idx, 'label'].lower()
        label = self.label_map[label_str]

        if self.transform:
            image = self.transform(image)

        return image, torch.tensor(label, dtype=torch.long)

# Load và chia tập Train/Val (80/20) giữ nguyên tỷ lệ lớp (stratify)
df_all = pd.read_csv(CSV_FILE)
df_clean = df_all[df_all['label'].isin(['good', 'ng'])].copy()

df_train, df_val = train_test_split(df_clean, test_size=0.2, stratify=df_clean['label'], random_state=42)
print(f"Số lượng Train: {len(df_train)} | Val: {len(df_val)}")

# Data Augmentation cơ bản cho tập Train
train_transform = transforms.Compose([
    transforms.Resize((IMG_SIZE, IMG_SIZE)),
    transforms.RandomHorizontalFlip(),
    transforms.RandomVerticalFlip(),
    transforms.ToTensor(),
    transforms.Normalize(mean=[0.485, 0.456, 0.406], std=[0.229, 0.224, 0.225])
])

val_transform = transforms.Compose([
    transforms.Resize((IMG_SIZE, IMG_SIZE)),
    transforms.ToTensor(),
    transforms.Normalize(mean=[0.485, 0.456, 0.406], std=[0.229, 0.224, 0.225])
])

train_loader = DataLoader(PadDataset(df_train, IMG_DIR, train_transform), batch_size=BATCH_SIZE, shuffle=True)
val_loader = DataLoader(PadDataset(df_val, IMG_DIR, val_transform), batch_size=BATCH_SIZE, shuffle=False)

# --- 3. KHỞI TẠO MODEL MOBILENETV2 ---
# Gọi model timm đúng mã 'mobilenetv2_050', tải pretrained weights
model = timm.create_model('mobilenetv2_050', pretrained=True, num_classes=2)
model = model.to(device)

criterion = nn.CrossEntropyLoss(label_smoothing=LABEL_SMOOTHING)
optimizer = optim.Adam(model.parameters(), lr=LR)

# --- 4. VÒNG LẶP HUẤN LUYỆN ---
best_bal_acc = 0.0

for epoch in range(EPOCHS):
    # Xử lý đóng băng mạng 4 epoch đầu
    if epoch < FREEZE_EPOCHS:
        for param in model.parameters():
            param.requires_grad = False
        for param in model.get_classifier().parameters():
            param.requires_grad = True
    elif epoch == FREEZE_EPOCHS:
        print("Đã mở khóa (unfreeze) toàn bộ mạng để train sâu!")
        for param in model.parameters():
            param.requires_grad = True

    # PHA TRAIN
    model.train()
    train_loss = 0.0
    for images, labels in train_loader:
        images, labels = images.to(device), labels.to(device)
        
        optimizer.zero_grad()
        outputs = model(images)
        loss = criterion(outputs, labels)
        loss.backward()
        optimizer.step()
        train_loss += loss.item()
        
    # PHA VALIDATION
    model.eval()
    val_loss = 0.0
    all_preds = []
    all_targets = []
    
    with torch.no_grad():
        for images, labels in val_loader:
            images, labels = images.to(device), labels.to(device)
            outputs = model(images)
            loss = criterion(outputs, labels)
            val_loss += loss.item()
            
            # Tính xác suất và lấy dự đoán
            preds = torch.argmax(outputs, dim=1)
            all_preds.extend(preds.cpu().numpy())
            all_targets.extend(labels.cpu().numpy())
            
    # Tính Balanced Accuracy (Chỉ số quyết định để lưu model)
    bal_acc = balanced_accuracy_score(all_targets, all_preds)
    
    print(f"Epoch {epoch+1}/{EPOCHS} | "
          f"Train Loss: {train_loss/len(train_loader):.4f} | "
          f"Val Loss: {val_loss/len(val_loader):.4f} | "
          f"Val Balanced Acc: {bal_acc:.4f}")
          
    # Chỉ lưu model khi Balanced Accuracy tăng
    if bal_acc > best_bal_acc:
        best_bal_acc = bal_acc
        torch.save(model.state_dict(), 'model2_best_bal_acc.pt')
        print(">>> Đã lưu model tốt nhất mới!")

print(f"Hoàn tất! Model xịn nhất đạt Balanced Accuracy = {best_bal_acc:.4f} đã được lưu thành 'model2_best_bal_acc.pt'")